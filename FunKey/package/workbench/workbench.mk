################################################################################
#
# workbench
#
################################################################################

WORKBENCH_VERSION = 1
WORKBENCH_SITE = $(BR2_EXTERNAL_FUNKEY_PATH)/package/workbench
WORKBENCH_SITE_METHOD = local
WORKBENCH_DEPENDENCIES = host-pkgconf libglib2 openssl libpng alsa-lib
WORKBENCH_LICENSE = GPL-2.0, MIT (LVGL)
WORKBENCH_CONF_OPTS = -DLVGL_DIR=$(TOPDIR)/platform/thirdparty/gui/lvgl-8/lvgl

define WORKBENCH_STARTUP_LINK
	ln -sf funkey-workbench $(TARGET_DIR)/usr/bin/t113boy-startup
endef
WORKBENCH_POST_INSTALL_TARGET_HOOKS += WORKBENCH_STARTUP_LINK

define WORKBENCH_INSTALL_INIT_SYSV
	$(INSTALL) -D -m 0755 $(@D)/S51gestures $(TARGET_DIR)/etc/init.d/S51gestures
endef

$(eval $(cmake-package))
