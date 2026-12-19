T113BOY_PMHID_VERSION = 1
T113BOY_PMHID_SITE = $(BR2_EXTERNAL_FUNKEY_PATH)/package/t113boy-pmhid/src
T113BOY_PMHID_SITE_METHOD = local
T113BOY_PMHID_LICENSE = GPL-2.0

$(eval $(kernel-module))
$(eval $(generic-package))
