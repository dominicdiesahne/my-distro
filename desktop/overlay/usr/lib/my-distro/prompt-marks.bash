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
# ~/.bashrc) ours moves to the end again before the next prompt.
# (1.16.0) A PROMPT_COMMAND set without keeping what it had
# (PROMPT_COMMAND=cmd, in ~/.bashrc or at the prompt) gets ours back from a
# DEBUG trap (__my_prompt_marks_trap, see below); (1.17.0) a DEBUG trap of
# the user's gets ours put in front of it (__my_prompt_marks_chain).
# (1.19.0) The image's bash (desktop/patches/bash/0002) puts the same marks
# around PS1 itself once all of PROMPT_COMMAND has run, if this file was read
# (it looks for the function __my_prompt_marks_ps1): that covers the two
# prompts the hooks here can't reach (a PROMPT_COMMAND set without ours that
# sets PS1 itself: the first one; together with a DEBUG trap of the user's:
# all of them). The hooks stay for a bash without that patch.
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
	__my_prompt_marks_ps1
	__my_prompt_marks_last
	# (1.17.0) our DEBUG trap didn't run since the last prompt (it runs
	# before every command, this one too): another one replaced it
	[[ -n ${__my_prompt_marks_ran-} ]] || __my_prompt_marks_chain
	__my_prompt_marks_ran=
	return "$s"                  # (the prompt's own $? stays the command's)
}

# the marks around PS1, if it hasn't got them
__my_prompt_marks_ps1() {
	case "${PS1-}" in
	*'133;B'*) ;;
	*) PS1='\[\e]133;D;$?\a\e]133;A\a\]'"${PS1-}"'\[\e]133;B\a\]' ;;
	esac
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

# (1.16.0) A PROMPT_COMMAND set without ours: the DEBUG trap runs before
# every command, also before the first one PROMPT_COMMAND runs, and puts
# ours back (at the end) when it is gone, and the marks around PS1 at once
# (bash read this prompt's PROMPT_COMMAND before: ours runs from the next
# one on). A PS1 the user's PROMPT_COMMAND sets after that is without them
# this once (bash runs a copy of PROMPT_COMMAND, and the trap runs only
# before a command, never after the last); my-term then finds the prompt
# itself (the cursor where the shell waits for a line). It is set as this
# file is read, from /etc/bash.bashrc or /etc/profile, before the user's
# own files (no DEBUG trap can be there yet: traps don't pass to another
# program, and while a file is sourced bash hides the DEBUG trap, so it
# couldn't be seen anyway). The command's $? stays (the function returns
# its first argument, the old $?; bash puts it back after the trap
# anyway), $_ too (the function's last argument is the old $_). Alone it
# returns 0 (with "shopt -s extdebug" anything else would skip the
# command).
__my_prompt_marks_trap() {
	__my_prompt_marks_ran=1
	if [[ ${PROMPT_COMMAND[*]-} != *__my_prompt_marks* ]]; then
		__my_prompt_marks_ps1
		__my_prompt_marks_last
	fi
	return "${1:-0}"
}

# (1.17.0) A DEBUG trap the user sets later (bash-preexec in ~/.bashrc, or
# at the prompt) replaced ours: before the next prompt __my_prompt_marks
# sees that ours didn't run and puts it in front of the user's, which then
# runs as before, with the command's $? and $_ (ours passes them on) and
# its own return value (extdebug); a DEBUG trap taken away (trap - DEBUG)
# gets ours alone back. Only with PROMPT_COMMAND still ours: one set
# without it together with a DEBUG trap of the user's leaves neither. The
# function has the trace attribute: in others bash hides the DEBUG trap.
__my_prompt_marks_chain() {
	local t
	t=$(trap -p DEBUG)
	[[ $t == *__my_prompt_marks_trap* ]] && return 0
	if [[ -z $t ]]; then
		trap '__my_prompt_marks_trap 0 "$_"' DEBUG
		return 0
	fi
	eval "set -- ${t#trap -- }"          # (trap -p quotes it: $1 the user's trap)
	trap -- "__my_prompt_marks_trap \"\$?\" \"\$_\"; $1" DEBUG
}
declare -ft __my_prompt_marks_chain

__my_prompt_marks_last
trap '__my_prompt_marks_trap 0 "$_"' DEBUG
