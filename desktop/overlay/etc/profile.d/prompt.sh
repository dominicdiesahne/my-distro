# Replaces Buildroot's bare "# " prompt: root@my-distro:~# in teal and light blue.
# The language: the session's (Settings, Language), else English
export LANG="${LANG:-en_US.UTF-8}"
PS1='\[\e[1;36m\]\u@\h\[\e[0m\]:\[\e[1;94m\]\w\[\e[0m\]\$ '
# 1.14.0: in xterm the prompt is marked with the invisible semantic prompt
# sequences (OSC 133: D;status ends the last command, A starts the prompt, B
# ends it) so that my-term (the screen reader in terminals) knows exactly
# where the command line starts, even after Ctrl+L. xterm ignores them. Only
# for xterm: the Linux console (TERM=linux or vt100) isn't known to skip
# unknown OSC strings. \[ \] keep them out of the width BusyBox's line editing
# counts (FEATURE_EDITING_FANCY_PROMPT); \a ends each one.
case "$TERM" in
xterm*)
	PS1='\[\e]133;D;$?\a\e]133;A\a\]'"$PS1"'\[\e]133;B\a\]'
	# 1.15.0: also around a prompt of the user's own: bash puts them back
	# before each prompt (PROMPT_COMMAND), see the file
	if [ -n "${BASH_VERSION-}" ] && [ -r /usr/lib/my-distro/prompt-marks.bash ]; then
		. /usr/lib/my-distro/prompt-marks.bash
	fi
	;;
esac
# 1.15.0: BusyBox ash reads ENV as an interactive shell starts, after
# ~/.profile: it puts the marks around a PS1 set there (in xterm only, see
# the file). (1.16.0) An ENV set already (the user's own, passed on from
# the session or a parent shell) is read from there first: it goes to
# MY_USER_ENV (a login shell started from one of ours finds ENV ours
# already, and MY_USER_ENV as it was).
if [ -r /usr/lib/my-distro/prompt-marks.sh ]; then
	case "${ENV-}" in
	'' | /usr/lib/my-distro/prompt-marks.sh) ;;
	*) export MY_USER_ENV="$ENV" ;;
	esac
	export ENV=/usr/lib/my-distro/prompt-marks.sh
fi
