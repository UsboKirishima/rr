/* rr - Lightweight terminal EPUB/PDF reader
 *
 * Copyright (c) 2024, Usbo Kirishima <usbo at github>
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *
 *   * Redistributions of source code must retain the above copyright notice,
 *     this list of conditions and the following disclaimer.
 *   * Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution.
 *   * Neither the name of the copyright holder nor the names of its
 *     contributors may be used to endorse or promote products derived from
 *     this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

/* PDF extraction lives in C++ because Poppler exposes only a C++ API. The
 * module's public surface is the small C ABI declared in pdf.h, so the rest of
 * rr remains plain C. */

#include "pdf.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <cctype>
#include <map>
#include <string>
#include <vector>
#include <strings.h>

#include <poppler/cpp/poppler-document.h>
#include <poppler/cpp/poppler-page.h>
#include <poppler/cpp/poppler-rectangle.h>
#include <poppler/cpp/poppler-toc.h>

extern "C" {
#include "book.h"
#include "html.h"
#include "util.h"
}

/* ==========================================================================
 * Poppler helpers
 * ========================================================================== */

static std::string to_std_string(const poppler::ustring &text) {
    const poppler::byte_array bytes = text.to_utf8();
    return std::string(bytes.data(), bytes.size());
}

static std::string xml_escape(const std::string &text) {
    std::string out;
    out.reserve(text.size() + 16);
    for (unsigned char c : text) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += "&quot;"; break;
            default: out.push_back(static_cast<char>(c)); break;
        }
    }
    return out;
}

static std::string trim(const std::string &text) {
    size_t begin = 0;
    while (begin < text.size() && isspace(static_cast<unsigned char>(text[begin]))) begin++;
    size_t end = text.size();
    while (end > begin && isspace(static_cast<unsigned char>(text[end - 1]))) end--;
    return text.substr(begin, end - begin);
}

static void set_error(char **out_error, const std::string &message) {
    if (out_error) *out_error = xstrdup(message.c_str());
}

/* ==========================================================================
 * Text reconstruction
 *
 * Poppler's word boxes carry both text and geometry. Grouping boxes by their
 * vertical position rebuilds physical lines; the vertical distance between
 * those lines decides where paragraphs begin. This is deliberately simpler
 * than a full PDF layout engine: it favours readable reflowed prose over
 * reproducing column geometry that cannot exist in a terminal anyway.
 * ========================================================================== */

struct TextLine {
    double y = 0.0;
    std::string text;
    double font_size = 0.0;
};

/* Find the font size used by most of the page's words. It serves as the body
 * size against which possible headings are compared. */
static double body_font_size(const std::vector<poppler::text_box> &boxes) {
    std::map<int, int> counts;
    for (const auto &box : boxes) {
        double size = box.get_font_size();
        if (size <= 0.0) continue;
        counts[static_cast<int>(size * 4 + 0.5)]++;
    }

    int best_bucket = 0;
    int best_count = 0;
    for (const auto &entry : counts) {
        if (entry.second > best_count) {
            best_count = entry.second;
            best_bucket = entry.first;
        }
    }
    return best_bucket > 0 ? best_bucket / 4.0 : 12.0;
}

static std::vector<TextLine> lines_from_boxes(const std::vector<poppler::text_box> &boxes,
                                              double body_size) {
    std::vector<TextLine> lines;
    TextLine current;
    bool has_current = false;
    double tolerance = std::max(1.5, body_size * 0.35);

    for (const auto &box : boxes) {
        std::string word = trim(to_std_string(box.text()));
        if (word.empty()) continue;

        const poppler::rectf bounds = box.bbox();
        if (has_current && std::abs(bounds.y() - current.y) > tolerance) {
            current.text = trim(current.text);
            if (!current.text.empty()) lines.push_back(current);
            current = TextLine();
            has_current = false;
        }

        if (!has_current) {
            current.y = bounds.y();
            has_current = true;
        }
        current.text += word;
        if (box.has_space_after()) current.text += ' ';
        current.font_size = std::max(current.font_size, box.get_font_size());
    }

    if (has_current) {
        current.text = trim(current.text);
        if (!current.text.empty()) lines.push_back(current);
    }
    return lines;
}

/* Fallback for PDFs whose text list is unavailable: use Poppler's physical
 * layout string and treat blank lines as paragraph separators. */
static std::vector<TextLine> lines_from_text(const std::string &text) {
    std::vector<TextLine> lines;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string line = trim(text.substr(start, end - start));
        if (!line.empty() && line[0] != '\f') {
            TextLine item;
            item.text = line;
            item.font_size = 12.0;
            lines.push_back(item);
        } else if (line.empty()) {
            TextLine blank;
            blank.y = -1.0; /* marker: paragraph break */
            blank.font_size = 12.0;
            lines.push_back(blank);
        }
        if (end == text.size()) break;
        start = end + 1;
    }
    return lines;
}

/* ==========================================================================
 * PDF bookmarks
 *
 * Poppler's C++ TOC API exposes titles and nesting but not destinations, so
 * bookmarks are matched against the headings detected in the text. Unmatched
 * bookmarks still appear in the table of contents and point at page one.
 * ========================================================================== */

struct Bookmark {
    std::string title;
    int level;
    int page_index;     /* Resolved from a matching heading, or -1 */
    std::string anchor; /* Empty when no matching heading was found */
};

static void collect_bookmarks(poppler::toc_item *item, int level,
                              std::vector<Bookmark> &out) {
    if (!item) return;
    const std::vector<poppler::toc_item *> children = item->children();
    for (poppler::toc_item *child : children) {
        std::string title = trim(to_std_string(child->title()));
        if (!title.empty()) out.push_back({title, level, -1, ""});
        collect_bookmarks(child, level + 1, out);
    }
}

/* Compare bookmark and heading text exactly, ignoring only case and leading
 * or trailing whitespace. A loose substring test would promote ordinary body
 * lines that merely mention a bookmark title. */
static bool titles_match(const std::string &a, const std::string &b) {
    std::string left = trim(a);
    std::string right = trim(b);
    if (left.empty() || right.empty()) return false;
    std::transform(left.begin(), left.end(), left.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    std::transform(right.begin(), right.end(), right.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return left == right;
}

/* ==========================================================================
 * XHTML construction
 *
 * The existing HTML parser already knows how to turn words, headings and
 * anchors into the semantic blocks the layout engine consumes. Emitting a
 * small XHTML document per PDF page reuses that parser instead of duplicating
 * its whitespace and typography rules here.
 * ========================================================================== */

struct DetectedHeading {
    std::string title;
    int level;
    size_t page_index;
    std::string anchor;
};

static std::string build_page_xhtml(const std::vector<TextLine> &lines,
                                    double body_size,
                                    const std::vector<Bookmark> &bookmarks,
                                    size_t page_index,
                                    std::vector<DetectedHeading> &headings) {
    std::string xhtml = "<html><head><meta charset=\"utf-8\"/></head><body>";
    std::string paragraph;
    size_t anchor_index = 0;

    auto flush_paragraph = [&]() {
        paragraph = trim(paragraph);
        if (!paragraph.empty()) {
            xhtml += "<p>" + xml_escape(paragraph) + "</p>";
            paragraph.clear();
        }
    };

    for (size_t i = 0; i < lines.size(); i++) {
        const TextLine &line = lines[i];
        if (line.text.empty()) {
            flush_paragraph();
            continue;
        }

        /* A line set noticeably larger than body copy is treated as a
         * heading. The word limit keeps all-caps opening paragraphs out. */
        size_t words = 0;
        bool in_word = false;
        for (char c : line.text) {
            bool space = isspace(static_cast<unsigned char>(c)) != 0;
            if (!space && !in_word) words++;
            in_word = !space;
        }
        bool heading = body_size > 0.0 && line.font_size >= body_size * 1.18 &&
                       words <= 20;

        /* PDF bookmarks are authoritative: if their title appears on this
         * page, the matching line becomes a navigable heading. */
        std::string heading_title = line.text;
        int heading_level = line.font_size >= body_size * 1.5 ? 1 : 2;
        for (const Bookmark &mark : bookmarks) {
            if (titles_match(mark.title, line.text)) {
                heading = true;
                heading_title = line.text;
                heading_level = std::min(6, std::max(1, mark.level + 1));
                break;
            }
        }

        double gap = 0.0;
        if (i > 0 && line.y > 0.0 && lines[i - 1].y > 0.0) {
            gap = line.y - lines[i - 1].y;
        }
        if (!paragraph.empty() && gap > body_size * 1.6) {
            flush_paragraph();
        }

        if (heading) {
            flush_paragraph();
            char anchor_buf[64];
            snprintf(anchor_buf, sizeof(anchor_buf), "pdf-p%zu-h%zu",
                     page_index + 1, ++anchor_index);
            xhtml += "<h" + std::to_string(heading_level) + " id=\"" + anchor_buf + "\">" +
                     xml_escape(heading_title) + "</h" + std::to_string(heading_level) + ">";
            headings.push_back({heading_title, heading_level, page_index, anchor_buf});
        } else {
            if (!paragraph.empty()) paragraph += ' ';
            paragraph += line.text;
        }
    }

    flush_paragraph();
    xhtml += "</body></html>";
    return xhtml;
}

/* ==========================================================================
 * Public PDF backend
 * ========================================================================== */

/* Add one synthetic TOC entry. */
static void add_toc_item(EpubBook *book, const std::string &title, int level,
                         size_t page_index, const std::string &anchor) {
    if (title.empty()) return;

    book->toc = (EpubTocItem *)xrealloc(book->toc, (book->toc_count + 1) * sizeof(EpubTocItem));
    EpubTocItem *item = &book->toc[book->toc_count++];
    memset(item, 0, sizeof(EpubTocItem));
    item->title = xstrdup(title.c_str());
    item->href = xstrdup("");
    item->full_path = xstrdup("");
    item->anchor = anchor.empty() ? NULL : xstrdup(anchor.c_str());
    item->level = level;
    item->spine_index = (int)page_index;
    item->play_order = (int)book->toc_count - 1;
}

/* Derive a readable fallback title from the file name. */
static std::string title_from_path(const char *filepath) {
    std::string path(filepath ? filepath : "");
    size_t slash = path.find_last_of('/');
    if (slash != std::string::npos) path = path.substr(slash + 1);
    size_t dot = path.find_last_of('.');
    if (dot != std::string::npos && dot > 0) path = path.substr(0, dot);
    if (path.empty()) path = "Untitled";
    return path;
}

struct EpubBook *pdf_open(const char *filepath, char **out_error) {
    if (!filepath || !*filepath) {
        set_error(out_error, "No PDF file specified");
        return NULL;
    }

    poppler::document *document = poppler::document::load_from_file(filepath);
    if (!document) {
        set_error(out_error, std::string("Failed to open PDF '") + filepath + "'");
        return NULL;
    }
    if (document->is_locked() && !document->unlock("", "")) {
        delete document;
        set_error(out_error, "Password-protected PDFs are not supported");
        return NULL;
    }

    const int page_count = document->pages();
    if (page_count <= 0) {
        delete document;
        set_error(out_error, "PDF has no pages");
        return NULL;
    }

    std::vector<Bookmark> bookmarks;
    poppler::toc *toc = document->create_toc();
    if (toc) {
        collect_bookmarks(toc->root(), 0, bookmarks);
        delete toc;
    }

    EpubBook *book = (EpubBook *)xcalloc(1, sizeof(EpubBook));
    book->format = BOOK_PDF;
    book->filepath = xstrdup(filepath);
    book->file_id = get_file_identifier(filepath);

    std::string meta_title = trim(to_std_string(document->get_title()));
    std::string meta_author = trim(to_std_string(document->get_author()));
    book->title = xstrdup(meta_title.empty() ? title_from_path(filepath).c_str() : meta_title.c_str());
    book->author = xstrdup(meta_author.empty() ? "Unknown Author" : meta_author.c_str());
    book->language = xstrdup("en");

    book->spine_count = (size_t)page_count;
    book->spine = (EpubSpineItem *)xcalloc(book->spine_count, sizeof(EpubSpineItem));
    book->docs = (ChapterDocument **)xcalloc(book->spine_count, sizeof(ChapterDocument *));

    std::vector<DetectedHeading> headings;
    for (int i = 0; i < page_count; i++) {
        char label[64];
        snprintf(label, sizeof(label), "page-%d", i + 1);

        EpubSpineItem *spine = &book->spine[i];
        spine->idref = xstrdup(label);
        spine->linear = true;
        spine->item = NULL;

        poppler::page *page = document->create_page(i);
        if (!page) continue;

        const std::vector<poppler::text_box> boxes =
            page->text_list(poppler::page::text_list_include_font);
        const double body_size = body_font_size(boxes);
        std::vector<TextLine> lines = boxes.empty()
                                          ? lines_from_text(to_std_string(page->text()))
                                          : lines_from_boxes(boxes, body_size);
        std::string xhtml = build_page_xhtml(lines, body_size, bookmarks,
                                             (size_t)i, headings);
        delete page;

        char default_title[64];
        snprintf(default_title, sizeof(default_title), "Page %d", i + 1);
        ChapterDocument *doc = html_parse_chapter(xhtml.data(), xhtml.size(), (size_t)i,
                                                  label, default_title, NULL);
        if (!doc) {
            /* Keep the spine and docs arrays aligned even for an unparsable
             * page; an empty chapter still produces one screen of output. */
            doc = (ChapterDocument *)xcalloc(1, sizeof(ChapterDocument));
            doc->spine_index = (size_t)i;
            doc->href = xstrdup(label);
            doc->title = xstrdup(default_title);
        }
        book->docs[i] = doc;
    }

    /* Bookmarks are authoritative, so they come first. Their destinations are
     * not exposed by Poppler's C++ TOC API; resolving each title against the
     * heading anchors found above gives them an exact page without relying on
     * private Poppler internals. */
    std::vector<bool> used_headings(headings.size(), false);
    for (Bookmark &mark : bookmarks) {
        for (size_t h = 0; h < headings.size(); h++) {
            if (used_headings[h] || !titles_match(mark.title, headings[h].title)) continue;
            mark.page_index = (int)headings[h].page_index;
            mark.anchor = headings[h].anchor;
            used_headings[h] = true;
            break;
        }
    }

    for (const Bookmark &mark : bookmarks) {
        add_toc_item(book, mark.title, mark.level,
                     mark.page_index >= 0 ? (size_t)mark.page_index : 0, mark.anchor);
    }
    for (size_t h = 0; h < headings.size(); h++) {
        if (used_headings[h]) continue;
        add_toc_item(book, headings[h].title, headings[h].level > 0 ? headings[h].level - 1 : 0,
                     headings[h].page_index, headings[h].anchor);
    }

    book->docs_loaded = 1;
    delete document;

    /* Synthetic spine items have no manifest entry; the layout engine only
     * needs their count and the cached documents. */
    return book;
}

bool pdf_is_file(const char *filepath) {
    if (!filepath || !*filepath) return false;

    FILE *file = fopen(filepath, "rb");
    if (file) {
        char magic[5] = {0};
        size_t read = fread(magic, 1, sizeof(magic) - 1, file);
        fclose(file);
        if (read == sizeof(magic) - 1) {
            if (memcmp(magic, "%PDF-", 5) == 0) return true;
            /* A zip container is an EPUB even if the filename says .pdf. */
            if (memcmp(magic, "PK", 2) == 0) return false;
        }
    }

    const char *dot = strrchr(filepath, '.');
    if (!dot) return false;
    return strcasecmp(dot, ".pdf") == 0;
}
