CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -std=c11
PKG_CFLAGS := $(shell pkg-config --cflags gtk+-3.0 vte-2.91)
PKG_LIBS := $(shell pkg-config --libs gtk+-3.0 vte-2.91)

TARGET := blue-terminal
SRCS := main.c

all: $(TARGET)

$(TARGET): $(SRCS)
	$(CC) $(CFLAGS) $(PKG_CFLAGS) -o $@ $(SRCS) $(PKG_LIBS)

clean:
	rm -f $(TARGET)

.PHONY: all clean
