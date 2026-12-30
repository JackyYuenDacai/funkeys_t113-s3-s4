################################################################################
#
# gnuboy
#
################################################################################

GNUBOY_VERSION = v1.2.3-funkey-s
GNUBOY_SITE_METHOD = git
GNUBOY_SITE = https://github.com/DrUm78/gnuboy.git
GNUBOY_LICENSE = GPL-2.0
GNUBOY_LICENSE_FILES = COPYING

GNUBOY_DEPENDENCIES = sdl sdl_image sdl_mixer sdl_ttf zlib

GNUBOY_CFLAGS = $(TARGET_CFLAGS) $(subst $\",,$(BR2_TARGET_OPTIMIZATION)) -mfloat-abi=hard -ffast-math -funsafe-math-optimizations

GNUBOY_CFLAGS += -ggdb -O3

GNUBOY_CONF_OPTS += CFLAGS="$(GNUBOY_CFLAGS)"
GNUBOY_CONF_OPTS += --prefix=$(TARGET_DIR)/usr/local --bindir=$(TARGET_DIR)/usr/games
GNUBOY_CONF_OPTS += --without-fb \
		    --without-svgalib \
		    --without-x \
		    --with-sdl

GNUBOY_CONF_ENV += SDL_CONFIG="$(STAGING_DIR)/usr/bin/sdl-config"

ifeq ($(BR2_PACKAGE_WORKBENCH),y)
GNUBOY_CFLAGS += -DT113BOY_MENU
define GNUBOY_INSTALL_MENU_HEADER
	$(INSTALL) -m 0644 $(BR2_EXTERNAL_FUNKEY_PATH)/package/workbench/legacy_menu.h $(@D)/sys/sdl/t113_legacy_menu.h
endef
GNUBOY_PRE_BUILD_HOOKS += GNUBOY_INSTALL_MENU_HEADER

define GNUBOY_INSTALL_MENU_MARKER
	$(INSTALL) -D -m 0644 /dev/null $(TARGET_DIR)/usr/share/t113boy/menus/sdlgnuboy
endef
GNUBOY_POST_INSTALL_TARGET_HOOKS += GNUBOY_INSTALL_MENU_MARKER
endif

define GNUBOY_CREATE_OPK
	$(INSTALL) -d -m 0755 $(TARGET_DIR)/usr/local/share/OPKs/Emulators
	$(HOST_DIR)/usr/bin/mksquashfs $(GNUBOY_PKGDIR)/opk/gb $(TARGET_DIR)/usr/local/share/OPKs/Emulators/gb_gnuboy_funkey-s.opk -all-root -noappend -no-exports -no-xattrs
	$(HOST_DIR)/usr/bin/mksquashfs $(GNUBOY_PKGDIR)/opk/gbc $(TARGET_DIR)/usr/local/share/OPKs/Emulators/gbc_gnuboy_funkey-s.opk -all-root -noappend -no-exports -no-xattrs
endef
GNUBOY_POST_INSTALL_TARGET_HOOKS += GNUBOY_CREATE_OPK

$(eval $(autotools-package))
