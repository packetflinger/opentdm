### OpenTDM Makefile ###
#
# Sources live in src/. Everything the build produces (objects, dependency
# files and the library) goes in build-<cpu>/ (eg build-x86_64), and
# "make release" puts its archive in release-<cpu>/ beside it, so "make clean"
# just removes those two directories.
#
# For verbose output, define V. Example: $ V=1 make

-include .config

ifndef CPU
    CPU := $(shell uname -m | sed -e s/i.86/i386/ -e s/amd64/x86_64/ -e s/sun4u/sparc64/ -e s/arm.*/arm/ -e s/sa110/arm/ -e s/alpha/axp/)
endif

ifndef REV
    REV := $(shell git rev-list HEAD | wc -l | tr -d " ")
endif

ifndef VER
    VER := r$(REV)~$(shell git rev-parse --short HEAD)
endif

CC ?= gcc
WINDRES ?= windres
STRIP ?= strip
OBJDUMP ?= objdump
RM ?= rm -f

CFLAGS ?= -std=c99 -O2 -fno-strict-aliasing -g -Wall -Wno-attribute-warning -Wno-unused-but-set-variable -MMD $(INCLUDES)
LDFLAGS ?= -shared
LIBS ?=

ifdef CONFIG_WINDOWS
    CC = i686-w64-mingw32-gcc
    WINDRES = i686-w64-mingw32-windres
    CFLAGS += -Duint8_t="unsigned char" \
              -Duint16_t="unsigned short int" \
              -Duint32_t="int" \
              -Duint64_t="unsigned long long" \
              -Din_addr_t="uint32_t"
    LDFLAGS += -mconsole
    LDFLAGS += -Wl,--nxcompat,--dynamicbase
    CURL_CFLAGS = -static -static-libgcc -DCURL_STATIC
    CFLAGS += -DHAVE_CURL $(CURL_CFLAGS) -DCURL_STATICLIB \
              -Ideps/win32/include
    LIBS += deps/win32/lib/libcurl.a \
            deps/win32/lib/libcrypto.a \
            deps/win32/lib/libcrypt32.a \
            deps/win32/lib/libz.a \
            deps/win32/lib/libssl.a \
            deps/win32/lib/libssh2.a \
            deps/win32/lib/libidn.a \
            deps/win32/lib/libiconv.a \
            deps/win32/lib/libintl.a \
            deps/win32/lib/libwldap32.a \
            deps/win32/lib/libgdi32.a \
            deps/win32/lib/libcrypto.a \
            deps/win32/lib/libcrypt32.a \
            deps/win32/lib/libssp.a \
            deps/win32/lib/libidn2.a \
            deps/win32/lib/libpthread.a \
            -static -static-libgcc
else
    CFLAGS += -fPIC -fvisibility=hidden
    CURL_CFLAGS ?= -Ideps/$(CPU)/curl/include
    CFLAGS += -DHAVE_CURL $(CURL_CFLAGS) -DCURL_STATICLIB \
              -Ideps/$(CPU)/openssl/include \
              -Ideps/$(CPU)/zlib/include
    LIBS +=   deps/$(CPU)/curl/lib/libcurl.a \
              deps/$(CPU)/openssl/lib/libssl.a \
              deps/$(CPU)/openssl/lib/libcrypto.a \
              deps/$(CPU)/zlib/lib/libz.a
endif

CFLAGS += -DC_ONLY
CFLAGS += -DOPENTDM_VERSION='"$(VER)"' -DOPENTDM_REVISION=$(REV)
RCFLAGS += -DOPENTDM_VERSION='\"$(VER)\"' -DOPENTDM_REVISION=$(REV)


OBJS := g_chase.o g_cmds.o g_combat.o g_func.o g_items.o g_main.o g_misc.o g_net.o \
g_phys.o g_save.o g_spawn.o g_svcmds.o g_target.o g_tdm_client.o g_tdm_cmds.o \
g_tdm_core.o g_tdm_curl.o g_tdm_macros.o g_tdm_stats.o g_tdm_vote.o g_trigger.o \
g_utils.o g_weapon.o mt19937.o p_client.o p_hud.o p_menu.o p_view.o p_weapon.o \
g_tdm_votemenu.o q_shared.o

ifdef CONFIG_WINDOWS
    CPU := x86
    OBJS += sys_win32.o
    OBJS += opentdm.o
    LIBS += -lws2_32
    TARGET ?= game$(CPU)-opentdm-$(VER).dll
    
else
    OBJS += sys_linux.o
    LIBS += -lm
    TARGET ?= game$(CPU)-opentdm-$(VER).so
endif

ifdef CONFIG_32BIT
	CFLAGS += -m32
	LDFLAGS += -m32
	CPU = x86
	TARGET ?= game$(CPU)-opentdm-$(VER).so
endif

# Set after the blocks above, which can change CPU.
SRCDIR := src
BUILDDIR ?= build-$(CPU)

OBJS := $(addprefix $(BUILDDIR)/,$(OBJS))
OUTPUT := $(BUILDDIR)/$(TARGET)

all: $(OUTPUT)

default: all

.PHONY: all default clean strip check-glibc release

# Define V=1 to show command line.
ifdef V
    Q :=
    E := @true
else
    Q := @
    E := @echo
endif

-include $(OBJS:.o=.d)

$(BUILDDIR):
	$(Q)mkdir -p $@

$(BUILDDIR)/%.o: $(SRCDIR)/%.c | $(BUILDDIR)
	$(E) [CC] $@
	$(Q)$(CC) -c $(CFLAGS) -o $@ $<

$(BUILDDIR)/%.o: $(SRCDIR)/%.rc | $(BUILDDIR)
	$(E) [RC] $@
	$(Q)$(WINDRES) $(RCFLAGS) -o $@ $<

$(OUTPUT): $(OBJS)
	$(E) [LD] $@
	$(Q)$(CC) $(LDFLAGS) -o $@ $^ $(LIBS)

clean:
	$(E) [CLEAN] $(BUILDDIR)
	$(Q)$(RM) -r $(BUILDDIR)
	$(E) [CLEAN] $(RELEASEDIR)
	$(Q)$(RM) -r $(RELEASEDIR)

strip: $(OUTPUT)
	$(E) [STRIP] $(OUTPUT)
	$(Q)$(STRIP) $(OUTPUT)

# A distributable archive: the built library plus every file in config/. Goes
# in release-<cpu>/ next to build-<cpu>/, and "make clean" removes it with the
# rest. .tar.gz everywhere except the Windows cross-build, which gets .zip.
#
# The files are staged in a directory named after the release and packed from
# there, so the archive unpacks into one directory instead of over whatever
# the user happens to be standing in. OpenTDM reads its .cfg files from the
# game directory itself, not a config/ subdirectory, so everything sits side
# by side ready to be copied across.
#
# The library is NOT stripped. Run "make strip" first for a smaller archive.
RELEASEDIR ?= release-$(CPU)
RELEASENAME := opentdm-$(VER)-$(CPU)
RELEASESTAGE := $(RELEASEDIR)/$(RELEASENAME)
CONFIGS := $(wildcard config/*)

ifdef CONFIG_WINDOWS
    RELEASEARCHIVE := $(RELEASEDIR)/$(RELEASENAME).zip
else
    RELEASEARCHIVE := $(RELEASEDIR)/$(RELEASENAME).tar.gz
endif

release: $(RELEASEARCHIVE)

$(RELEASEARCHIVE): $(OUTPUT) $(CONFIGS)
	$(E) [STAGE] $(RELEASESTAGE)
	$(Q)$(RM) -r $(RELEASESTAGE)
	$(Q)mkdir -p $(RELEASESTAGE)
	$(Q)cp $(OUTPUT) $(RELEASESTAGE)/
	$(Q)cp $(CONFIGS) $(RELEASESTAGE)/
	$(E) [PACK] $@
	$(Q)$(RM) $@
ifdef CONFIG_WINDOWS
	$(Q)cd $(RELEASEDIR) && zip -q -r $(RELEASENAME).zip $(RELEASENAME)
else
	$(Q)tar -czf $@ -C $(RELEASEDIR) $(RELEASENAME)
endif
	$(Q)$(RM) -r $(RELEASESTAGE)

# Show the oldest glibc the library will load on, and the symbols that need
# it. A library only runs on the glibc it was built against or newer, so a
# build machine with a newer glibc can raise this without any code change.
check-glibc: $(OUTPUT)
	$(Q)v=$$($(OBJDUMP) -T $< | grep -o 'GLIBC_[0-9][0-9.]*' | sort -u -V | tail -n 1); \
	if [ -z "$$v" ]; then echo "$< doesn't link against glibc"; exit 0; fi; \
	echo "$< needs glibc $${v#GLIBC_} or newer, for:"; \
	$(OBJDUMP) -T $< | grep "($$v)" | awk '{print "    " $$NF}' | sort -u

