# rr - Lightweight terminal user interface EPUB/PDF reader
# C99 reader core with libzip, libxml2, and ncursesw; PDF extraction is
# isolated in a small C++ bridge to Poppler.

CC ?= gcc
CXX ?= g++
CFLAGS ?= -std=c99 -Wall -Wextra -pedantic -O2
CXXFLAGS ?= -std=c++17 -Wall -Wextra -pedantic -O2
CPPFLAGS ?= -I.

# Package dependencies. Poppler's C++ binding is wrapped in src/pdf.cpp so the
# rest of the reader stays C99.
PKGS = libxml-2.0 libzip ncursesw
PDF_PKGS = poppler-cpp
PKG_CFLAGS = $(shell pkg-config --cflags $(PKGS))
PKG_LIBS = $(shell pkg-config --libs $(PKGS))
PDF_CFLAGS = $(shell pkg-config --cflags $(PDF_PKGS))
PDF_LIBS = $(shell pkg-config --libs $(PDF_PKGS))

ALL_CFLAGS = $(CFLAGS) $(CPPFLAGS) $(PKG_CFLAGS)
ALL_CXXFLAGS = $(CXXFLAGS) $(CPPFLAGS) $(PDF_CFLAGS)
ALL_LIBS = $(PKG_LIBS) $(PDF_LIBS) -lm

PREFIX ?= /usr/local
BINDIR ?= $(PREFIX)/bin

SRCS = rr.c \
       src/book.c \
       src/util.c \
       src/css.c \
       src/epub.c \
       src/html.c \
       src/layout.c \
       src/state.c \
       src/ui.c

CPP_SRCS = src/pdf.cpp

OBJS = $(SRCS:.c=.o) $(CPP_SRCS:.cpp=.o)
TARGET = rr

.PHONY: all debug clean install uninstall test

all: $(TARGET)

# Link with the C++ compiler because the PDF bridge uses Poppler's C++ API.
$(TARGET): $(OBJS)
	$(CXX) $(ALL_CXXFLAGS) -o $@ $(OBJS) $(ALL_LIBS)

%.o: %.c
	$(CC) $(ALL_CFLAGS) -c $< -o $@

%.o: %.cpp
	$(CXX) $(ALL_CXXFLAGS) -c $< -o $@

# Sanitizer flags change how every object is compiled, so debug always starts
# from a clean tree instead of mixing instrumented and plain objects.
debug:
	$(MAKE) clean
	$(MAKE) CFLAGS="-std=c99 -Wall -Wextra -pedantic -g3 -O0 -fsanitize=address,undefined" \
	        CXXFLAGS="-std=c++17 -Wall -Wextra -pedantic -g3 -O0 -fsanitize=address,undefined" $(TARGET)

clean:
	rm -f $(OBJS) $(TARGET) a.out

install: $(TARGET)
	install -d $(DESTDIR)$(BINDIR)
	install -m 755 $(TARGET) $(DESTDIR)$(BINDIR)/$(TARGET)

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/$(TARGET)
