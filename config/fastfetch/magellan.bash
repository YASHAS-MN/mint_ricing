# Magellan greeting: picks a layout that fits the current terminal width.
# Source this near the top of ~/.bashrc, before anything runs fastfetch.
function fastfetch {
  local d=~/.config/fastfetch rows cols
  # With arguments, or when piped, behave like the normal command.
  if (( $# )) || [[ ! -t 1 ]]; then command fastfetch "$@"; return; fi
  read -r rows cols < <(stty size 2>/dev/null </dev/tty)
  : "${rows:=24}" "${cols:=80}"
  if   (( cols >= 88 && rows >= 32 )); then command fastfetch -c "$d/magellan.jsonc"
  elif (( cols >= 76 ));  then command fastfetch -c "$d/magellan-side.jsonc"
  elif (( cols >= 46 && rows >= 40 )); then command fastfetch -c "$d/magellan-narrow.jsonc" --logo-position top
  else command fastfetch -c "$d/magellan-narrow.jsonc" --logo none
  fi
}
