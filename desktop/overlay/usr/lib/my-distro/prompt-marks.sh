# The semantic prompt marks in BusyBox ash (1.15.0), also with a prompt of
# the user's own: /etc/profile.d/prompt.sh sets ENV to this file, and ash
# reads ENV when an interactive shell starts, after /etc/profile and
# ~/.profile. A PS1 set in ~/.profile, or inherited without them, gets the
# OSC 133 marks my-term finds the command line by (see prompt.sh); one that
# has them is left as it is. ash has no PROMPT_COMMAND: a PS1 set later, at
# the prompt, stays without them ((1.16.0) my-term then finds the prompt
# itself: the cursor where the shell waits for a line).
# (1.16.0) An ENV of the user's own that was set before prompt.sh ran (in
# the environment the session or a parent shell passed on) isn't lost:
# prompt.sh keeps it in MY_USER_ENV and this file reads it first, as the
# shell would have (also in shells that aren't interactive or not in
# xterm), then puts the marks around the PS1 it may have set. One set in
# ~/.profile replaces ours (my-term finds the prompt then, as above).
# Only BusyBox's ash in xterm gets the marks (other shells that read ENV, a
# POSIX bash, zsh as sh, ksh, write other prompt escapes); no "return" (ENV
# isn't sourced like a "." file in every shell). The shell's program is
# read from /proc/$$/exe; a user's subshell may not read it (the image's
# ptrace limit: $(...) is a child of the shell), so an empty answer counts
# as BusyBox's ash when the shell is neither bash, zsh nor ksh.
if [ -n "${MY_USER_ENV-}" ] && [ "$MY_USER_ENV" != /usr/lib/my-distro/prompt-marks.sh ]; then
	case "$MY_USER_ENV" in
	*'$'* | *'`'*) eval "__my_user_env=\"$MY_USER_ENV\"" ;;   # (ENV is expanded, like $HOME/.shrc)
	*) __my_user_env=$MY_USER_ENV ;;
	esac
	if [ "$__my_user_env" != /usr/lib/my-distro/prompt-marks.sh ] && [ -r "$__my_user_env" ]; then
		. "$__my_user_env"
	fi
	unset __my_user_env
fi
case "$-:${TERM-}" in
*i*:xterm*)
	case "$(readlink /proc/$$/exe 2>/dev/null)${BASH_VERSION-}${ZSH_VERSION-}${KSH_VERSION-}" in
	*/busybox* | '')
		case "${PS1-}" in
		*'133;B'*) ;;
		*) PS1='\[\e]133;D;$?\a\e]133;A\a\]'"${PS1-}"'\[\e]133;B\a\]' ;;
		esac
		;;
	esac
	;;
esac
