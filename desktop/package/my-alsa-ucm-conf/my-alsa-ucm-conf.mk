################################################################################
#
# my-alsa-ucm-conf: ALSA's use case manager profiles (BSD-3-Clause), ~4 MB.
# alsa-lib (with UCM, which PipeWire selects) reads them from
# /usr/share/alsa/ucm2; PipeWire's ALSA monitor (and so WirePlumber) uses
# them to name and wire the ports of a card: without them the SOF cards of
# newer Intel laptops show no microphone and a wrong speaker or headset
# choice. Buildroot has no such package. The download is checked against
# my-alsa-ucm-conf.hash; keep the version in step with alsa-lib's.
#
################################################################################

MY_ALSA_UCM_CONF_VERSION = 1.2.16.1
MY_ALSA_UCM_CONF_SOURCE = alsa-ucm-conf-$(MY_ALSA_UCM_CONF_VERSION).tar.bz2
MY_ALSA_UCM_CONF_SITE = https://www.alsa-project.org/files/pub/lib
MY_ALSA_UCM_CONF_LICENSE = BSD-3-Clause
MY_ALSA_UCM_CONF_LICENSE_FILES = LICENSE
MY_ALSA_UCM_CONF_DEPENDENCIES = alsa-lib

# Only ucm2 (the old "ucm" folder is for alsa-lib before 1.2). cp -a keeps
# the many links (one card name -> one profile).
define MY_ALSA_UCM_CONF_INSTALL_TARGET_CMDS
	$(INSTALL) -d -m 0755 $(TARGET_DIR)/usr/share/alsa
	cp -a $(@D)/ucm2 $(TARGET_DIR)/usr/share/alsa/
endef

$(eval $(generic-package))