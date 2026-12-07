# /etc/bash.bashrc (1.15.0): read by an interactive bash that isn't a login
# shell (bash typed in a terminal), before ~/.bashrc; bash is built to read
# it (desktop/patches/bash). Login shells read /etc/profile instead.
# The semantic prompt marks my-term (the screen reader in terminals) finds
# the command line by, around any prompt (in xterm only, see the file):
if [ -r /usr/lib/my-distro/prompt-marks.bash ]; then
	. /usr/lib/my-distro/prompt-marks.bash
fi
