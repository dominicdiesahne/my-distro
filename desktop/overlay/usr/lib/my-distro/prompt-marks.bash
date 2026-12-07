# The semantic prompt marks in bash (1.15.0), also with a prompt of the
# user's own. my-term (the screen reader in terminals, panel/my-term.c)
# finds where the command line starts by them: OSC 133 "D;status" ends the
# last command, "A" starts the prompt, "B" ends it (see
# /etc/profile.d/prompt.sh, which puts them into the desktop's prompt).
#
# A PS1 set later (in ~/.bash_profile or ~/.bashrc, or anew before each
# prompt by a prompt program) hasn't got them, so before each prompt
# __my_prompt_marks puts them around PS1 when PS1 lacks them, like the
# shell integration of VS Code or WezTerm. It runs from PROMPT_COMMAND,
# after the user's own commands there: they are kept (a string: ours comes
# on a line of its own after them; bash 5.1's array: ours is the last
# element), and if the user's own come after ours later (appended in
# ~/.bashrc) ours moves to the end again before the next prompt. A
# PROMPT_COMMAND set without keeping what it had (PROMPT_COMMAND=cmd)
# drops it, and the marks are those of the PS1 alone.
#
# Sourced by /etc/profile.d/prompt.sh (login shells) and /etc/bash.bashrc
# (the others: bash reads it, desktop/patches/bash). Only interactive
# shells in xterm (the Linux console isn't known to skip unknown escape
# sequences); nothing is put in twice.
[ -n "${BASH_VERSION-}" ] || return 0
case "$-" in *i*) ;; *) return 0 ;; esac
case "${TERM-}" in xterm*) ;; *) return 0 ;; esac

__my_prompt_marks() {
	local s=$?
	case "${PS1-}" in
	*'133;B'*) ;;
	*) PS1='\[\e]133;D;$?\a\e]133;A\a\]'"${PS1-}"'\[\e]133;B\a\]' ;;
	esac
	__my_prompt_marks_last
	return "$s"                  # (the prompt's own $? stays the command's)
}

# __my_prompt_marks is the last thing PROMPT_COMMAND runs (it is put there)
__my_prompt_marks_last() {
	local e last= a=()
	local -                      # (the user's "set -u" back after the function)
	set +u
	if (( BASH_VERSINFO[0] * 100 + BASH_VERSINFO[1] >= 501 )) &&
	   [[ ${PROMPT_COMMAND@a} == *a* ]]; then
		for e in "${PROMPT_COMMAND[@]}"; do
			last=$e
		done
		[[ $last == __my_prompt_marks ]] && return 0
		for e in "${PROMPT_COMMAND[@]}"; do
			[[ $e == __my_prompt_marks ]] || a+=("$e")
		done
		PROMPT_COMMAND=("${a[@]}" __my_prompt_marks)
		return 0
	fi
	# a string (before bash 5.1 only an array's first element runs: the same)
	case "${PROMPT_COMMAND-}" in
	*__my_prompt_marks) return 0 ;;
	*__my_prompt_marks*)         # (":", so that "...\n; cmd" stays a command)
		PROMPT_COMMAND=${PROMPT_COMMAND//__my_prompt_marks/:} ;;
	esac
	PROMPT_COMMAND="${PROMPT_COMMAND:+$PROMPT_COMMAND$'\n'}__my_prompt_marks"
	return 0
}

__my_prompt_marks_last
