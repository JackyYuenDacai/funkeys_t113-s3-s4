################################################################################
#
# t113-browser
#
################################################################################

T113_BROWSER_VERSION = 3.11
T113_BROWSER_SOURCE = netsurf_$(T113_BROWSER_VERSION).orig.tar.gz
T113_BROWSER_SITE = https://deb.debian.org/debian/pool/main/n/netsurf
T113_BROWSER_EXTRA_DOWNLOADS = \
	https://deb.debian.org/debian/pool/main/o/openssl/openssl_3.5.6.orig.tar.gz \
	https://curl.se/download/curl-8.19.0.tar.xz \
	https://storage.googleapis.com/downloads.webmproject.org/releases/webp/libwebp-1.6.0.tar.gz \
	https://curl.se/ca/cacert-2025-12-02.pem
T113_BROWSER_LICENSE = GPL-2.0 with OpenSSL exception, Apache-2.0 (OpenSSL), curl, BSD-3-Clause (WebP), MPL-2.0 (CA bundle)
T113_BROWSER_LICENSE_FILES = netsurf/COPYING openssl-3.5.6/LICENSE.txt curl-8.19.0/COPYING libwebp-1.6.0/COPYING
T113_BROWSER_DEPENDENCIES = host-pkgconf host-bison host-flex host-gperf host-libpng \
	dejavu fonts-droid freetype expat jpeg libpng zlib

define T113_BROWSER_UNPACK_LIBS
	tar -C $(@D) -xf $(T113_BROWSER_DL_DIR)/openssl_3.5.6.orig.tar.gz
	tar -C $(@D) -xf $(T113_BROWSER_DL_DIR)/curl-8.19.0.tar.xz
	tar -C $(@D) -xf $(T113_BROWSER_DL_DIR)/libwebp-1.6.0.tar.gz
endef
T113_BROWSER_POST_EXTRACT_HOOKS += T113_BROWSER_UNPACK_LIBS

define T113_BROWSER_CONFIGURE_CMDS
	cd $(@D) && $(TARGET_MAKE_ENV) MAKEFLAGS="-j$(PARALLEL_JOBS)" \
		sh $(T113_BROWSER_PKGDIR)/build-deps.sh "$(TARGET_CC)" "$(TARGET_AR)" "$(PKG_CONFIG_HOST_BINARY)"
endef

# nsgenbind generates the DOM bindings on the build host before cross-compiling.
define T113_BROWSER_BUILD_CMDS
	$(HOST_MAKE_ENV) $(MAKE) -C $(@D)/nsgenbind CC="$(HOSTCC)" \
		NSSHARED="$(@D)/buildsystem" PREFIX="$(@D)/tmpusr" VARIANT=release install
	cp $(T113_BROWSER_PKGDIR)/Makefile.config $(@D)/netsurf/
	cp $(addprefix $(T113_BROWSER_PKGDIR)/,handheld.inc panel.c panel.h) $(@D)/netsurf/frontends/framebuffer/
	$(RM) $(@D)/tmpusr/build-stamp
	$(TARGET_MAKE_ENV) CFLAGS="$(TARGET_CFLAGS) -I$(@D)/tmpusr/include -Wno-error=deprecated-declarations" \
		LDFLAGS="-L$(@D)/tmpusr/lib $(TARGET_LDFLAGS)" \
		$(MAKE) -C $(@D) TARGET=framebuffer PREFIX=/usr TMP_PREFIX=$(@D)/tmpusr \
		BUILD_CC="$(HOSTCC)" CC="$(TARGET_CC)" AR="$(TARGET_AR)" \
		PKG_CONFIG="$(PKG_CONFIG_HOST_BINARY)" BISON="$(HOST_DIR)/bin/bison" \
		FLEX="$(HOST_DIR)/bin/flex" NSBUILD_TARG= NSFB_SDL_AVAILABLE=no \
		NETSURF_CONFIG="BUILD_CFLAGS='$(HOST_CFLAGS)' BUILD_LDFLAGS='$(HOST_LDFLAGS) -lpng -lz'" build
endef

define T113_BROWSER_INSTALL_TARGET_CMDS
	cd $(@D) && sh $(T113_BROWSER_PKGDIR)/install.sh $(TARGET_DIR) $(T113_BROWSER_PKGDIR) $(T113_BROWSER_DL_DIR)
endef

$(eval $(generic-package))
