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

#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif

#include "book.h"
#include "pdf.h"
#include "util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ==========================================================================
 * Format-independent facade
 * ========================================================================== */

Book *book_open(const char *filepath, char **out_error) {
    if (!filepath || !*filepath) {
        if (out_error) *out_error = xstrdup("No book file specified");
        return NULL;
    }

    if (pdf_is_file(filepath)) {
        return (Book *)pdf_open(filepath, out_error);
    }
    return (Book *)epub_open(filepath, out_error);
}

void book_close(Book *book) {
    epub_close(book);
}

bool book_load_documents(Book *book) {
    return epub_load_documents(book);
}

const ChapterDocument *book_get_document(Book *book, size_t index) {
    return epub_get_document(book, index);
}

/* Print metadata and hierarchical Table of Contents to stdout. */
void book_print_info(const Book *book) {
    if (!book) return;
    if (book->format == BOOK_EPUB) {
        epub_print_info(book);
        return;
    }

    printf("Title:     %s\n", book->title ? book->title : "Unknown");
    printf("Author:    %s\n", book->author ? book->author : "Unknown");
    printf("Language:  %s\n", book->language ? book->language : "Unknown");
    printf("Chapters:  %zu PDF pages\n", book->spine_count);
    printf("TOC Items: %zu entries\n\n", book->toc_count);

    printf("Table of Contents:\n");
    for (size_t i = 0; i < book->toc_count; i++) {
        for (int l = 0; l < book->toc[i].level; l++) {
            printf("  ");
        }
        printf("• %s", book->toc[i].title);
        if (book->toc[i].spine_index >= 0) {
            printf(" (PDF page %d)", book->toc[i].spine_index + 1);
        }
        printf("\n");
    }
}
