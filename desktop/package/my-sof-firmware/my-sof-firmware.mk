################################################################################
#
# my-sof-firmware: Sound Open Firmware (SOF) of the audio DSP in Intel
# laptops from Tiger Lake on (and some older ones): signed firmware (.ri)
# and topologies (.tplg), ~16 MB once xz-compressed (post-build.sh). The
# kernel's SOF driver (linux-gui.fragment) needs them for the laptop's
# digital microphones, and often the speakers. Buildroot's linux-firmware
# has none of them (only MediaTek's). The download is checked against
# my-sof-firmware.hash.
#
# The .ldc files (a dictionary for reading the DSP's debug log, ~7 MB) and
# the install script and tools are left out.
#
################################################################################

MY_SOF_FIRMWARE_VERSION = 2026.09.2
MY_SOF_FIRMWARE_SITE = https://github.com/thesofproject/sof-bin/releases/download/v$(MY_SOF_FIRMWARE_VERSION)
MY_SOF_FIRMWARE_SOURCE = sof-bin-$(MY_SOF_FIRMWARE_VERSION).tar.gz
MY_SOF_FIRMWARE_LICENSE = Intel (redistributable firmware)
MY_SOF_FIRMWARE_LICENSE_FILES = LICENCE.Intel
MY_SOF_FIRMWARE_REDISTRIBUTE = YES

# Same layout as the release's install.sh: /lib/firmware/intel/sof (older
# platforms, IPC3), sof-ipc4 and sof-ipc4-lib (Meteor Lake and newer),
# sof-tplg and sof-ipc4-tplg (topologies; sof-ace-tplg is a link to
# sof-ipc4-tplg). cp -a keeps the links to the signed files.
define MY_SOF_FIRMWARE_INSTALL_TARGET_CMDS
	$(INSTALL) -d -m 0755 $(TARGET_DIR)/lib/firmware/intel
	for d in sof sof-ipc4 sof-ipc4-lib sof-tplg sof-ipc4-tplg; do \
		cp -a $(@D)/$$d $(TARGET_DIR)/lib/firmware/intel/ || exit 1; \
	done
	ln -sfn sof-ipc4-tplg $(TARGET_DIR)/lib/firmware/intel/sof-ace-tplg
	find $(TARGET_DIR)/lib/firmware/intel -name '*.ldc' -delete
endef

$(eval $(generic-package))