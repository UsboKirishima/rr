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

#ifndef RR_BOOK_H
#define RR_BOOK_H

#include "epub.h"

/* The shared in-memory model used by both backends. */
typedef EpubBook Book;

/* ==========================================================================
 * Format-independent book API
 *
 * Opening decides the backend from the file's magic bytes (with the filename
 * extension as a fallback). Everything after that - caching, layout, search
 * and persistent state - works on the same `Book` model.
 * ========================================================================== */

/* Open an EPUB or PDF file.
 *
 * Returns an allocated Book on success. On failure, returns NULL and sets
 * *out_error (if non-NULL) to an allocated message the caller must free. */
Book *book_open(const char *filepath, char **out_error);

/* Close any book opened with book_open. */
void book_close(Book *book);

/* Ensure the reading cache is populated. Idempotent for both backends. */
bool book_load_documents(Book *book);

/* Borrow a cached chapter document (page for PDFs). */
const ChapterDocument *book_get_document(Book *book, size_t index);

/* Print metadata and table of contents for `--info`. */
void book_print_info(const Book *book);

#endif /* RR_BOOK_H */
