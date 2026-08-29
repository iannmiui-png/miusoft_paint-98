# Piet++ Paint
#   make            cross-compile for Windows with MinGW
#   make CC=gcc     native build if you are already on Windows with gcc

CC      ?= i686-w64-mingw32-gcc
CFLAGS  ?= -O2 -Wall -Wextra -mwindows
LDLIBS  ?= -lcomdlg32

pietpaint.exe: pietpaint.c
	$(CC) $(CFLAGS) -o $@ $< $(LDLIBS)

clean:
	rm -f pietpaint.exe
