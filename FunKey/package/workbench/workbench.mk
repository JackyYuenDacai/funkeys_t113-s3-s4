################################################################################
#
# workbench
#
################################################################################

WORKBENCH_VERSION = 1
WORKBENCH_SITE = $(BR2_EXTERNAL_FUNKEY_PATH)/package/workbench
WORKBENCH_SITE_METHOD = local
WORKBENCH_DEPENDENCIES = host-pkgconf libglib2 openssl libpng jpeg-turbo libarchive zlib alsa-lib alsa-utils mpg123 sdl
WORKBENCH_LICENSE = GPL-2.0, MIT (LVGL)
WORKBENCH_CONF_OPTS = -DLVGL_DIR=$(TOPDIR)/platform/thirdparty/gui/lvgl-8/lvgl

define WORKBENCH_STARTUP_LINK
	for name in Wave Arcade Pocket; do \
		$(INSTALL) -D -m 0644 "$(@D)/examples/$$name.t113theme" "$(TARGET_DIR)/usr/share/t113boy/builtin/$$name.t113theme" || exit 1; \
	done
	$(INSTALL) -D -m 0644 $(@D)/examples/Matrix.t113theme $(TARGET_DIR)/usr/share/t113boy/Matrix.t113theme
	$(INSTALL) -D -m 0644 $(@D)/examples/Aurora.t113theme $(TARGET_DIR)/usr/share/t113boy/Aurora.t113theme
	ln -sf funkey-workbench $(TARGET_DIR)/usr/bin/t113boy-startup
endef
WORKBENCH_POST_INSTALL_TARGET_HOOKS += WORKBENCH_STARTUP_LINK

define WORKBENCH_INSTALL_INIT_SYSV
	$(INSTALL) -D -m 0755 $(@D)/S51gestures $(TARGET_DIR)/etc/init.d/S51gestures
	$(INSTALL) -D -m 0755 $(@D)/S52ds4 $(TARGET_DIR)/etc/init.d/S52ds4
endef

$(eval $(cmake-package))
