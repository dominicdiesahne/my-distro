# The semantic prompt marks in BusyBox ash (1.15.0), also with a prompt of
# the user's own: /etc/profile.d/prompt.sh sets ENV to this file (unless
# ENV is set already), and ash reads ENV when an interactive shell starts,
# after /etc/profile and ~/.profile. A PS1 set in ~/.profile, or inherited
# without them, gets the OSC 133 marks my-term finds the command line by
# (see prompt.sh); one that has them is left as it is. ash has no
# PROMPT_COMMAND: a PS1 set later, at the prompt, stays without them.
# Only BusyBox's ash in xterm (other shells that read ENV, a POSIX bash,
# zsh as sh, ksh, write other prompt escapes); no "return" (ENV isn't
# sourced like a "." file in every shell). The shell's program is read
# from /proc/$$/exe; a user's subshell may not read it (the image's ptrace
# limit: $(...) is a child of the shell), so an empty answer counts as
# BusyBox's ash when the shell is neither bash, zsh nor ksh.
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
