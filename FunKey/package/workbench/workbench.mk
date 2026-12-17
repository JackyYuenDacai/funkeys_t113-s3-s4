################################################################################
#
# workbench
#
################################################################################

WORKBENCH_VERSION = 1
WORKBENCH_SITE = $(BR2_EXTERNAL_FUNKEY_PATH)/package/workbench
WORKBENCH_SITE_METHOD = local
WORKBENCH_LICENSE = GPL-2.0, MIT (LVGL)
WORKBENCH_CONF_OPTS = -DLVGL_DIR=$(TOPDIR)/platform/thirdparty/gui/lvgl-8/lvgl

$(eval $(cmake-package))
