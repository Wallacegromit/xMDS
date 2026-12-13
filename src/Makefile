# xMDS - HP 85150B MDS remake (X11 / Motif / ngspice)
VERSION = 2.3c

CC      ?= cc
CFLAGS  ?= -O2 -g -Wall -Wextra -Wno-unused-parameter
CFLAGS  += -std=gnu99
LDLIBS  = -lXm -lXt -lX11 -lm
PREFIX  ?= ../bin

SRCS = main.c mdi.c schem.c plot.c dialogs.c design.c complib.c \
       symbol.c netlist.c sim.c expr.c units.c touchstone.c \
       spicelib.c hier.c optim.c vfit.c monte.c results.c artwork.c
OBJS = $(SRCS:.c=.o)

all: xmds

xmds: $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) $(LDFLAGS) $(LDLIBS)

$(OBJS): xmds.h

# installs xmds-$(VERSION) and the link xmds -> xmds-$(VERSION); an
# xmds-$(VERSION) already there is kept as xmds-$(VERSION).old
install: xmds
	mkdir -p $(DESTDIR)$(PREFIX)
	if [ -f $(DESTDIR)$(PREFIX)/xmds-$(VERSION) ]; then \
	    cp -p $(DESTDIR)$(PREFIX)/xmds-$(VERSION) \
	          $(DESTDIR)$(PREFIX)/xmds-$(VERSION).old; fi
	cp xmds $(DESTDIR)$(PREFIX)/xmds-$(VERSION)
	ln -sf xmds-$(VERSION) $(DESTDIR)$(PREFIX)/xmds

clean:
	rm -f $(OBJS) xmds

.PHONY: all clean install
