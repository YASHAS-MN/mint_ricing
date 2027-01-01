# MAGELLAN maintenance contract
Read HANDOFF.md first. This repository is the source backup for the owner's
Linux Mint / Hyprland / Noctalia rice. The active system is not the repository.

For every new or modified rice:
1. Check the active source and exact launch/config wiring. Preserve the
   current design, existing features and user settings.
2. Work in a reversible trial first; validate on the target before claiming
   it works. Never change boot, display-manager, lock-screen security,
   packages or global services without explicit approval.
3. Run `python3 scripts/magellan-maintain.py status` from the checkout.
   Compare live and tracked files. Include all relevant source, build scripts,
   templates and wiring in Git. Add new components to the maintenance mapping
   and document where their source lives; a binary is not a source backup.
4. Keep personal paths, email, GitHub account settings, logs, history, tokens,
   wallpaper collections, cached files, before-state backups, private
   configuration and generated binaries out of public commits. Sanitize
   machine-specific references; never bulk-copy the home directory.
5. Update README.md, HANDOFF.md, CHANGELOG.md and build/undo instructions
   when the feature changes them. Record measured performance separately;
   distinguish tested behavior, estimates and untested cases.
6. Review `git diff --check`, `git diff`, and the staged file list. Run
   appropriate tests. Explain what changed and what was not verified.
7. Commit/push only when the owner explicitly authorizes it. Never force-push
   or overwrite unrelated work. Do not run install.sh just to pull a backup.

No extra resident processes for maintenance. The private local snapshot command
is optional and must never be uploaded to the public repository.
