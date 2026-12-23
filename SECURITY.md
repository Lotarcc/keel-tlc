# Security

## Report a problem

Please do not open a public issue. Use [GitHub's private report form](https://github.com/Lotarcc/keel-tlc/security/advisories/new) instead; only the maintainer, @Lotarcc, can read it.

Say what an attacker could do, how to repeat it, and which version you use. This is a hobby project of one person: you can expect a first answer within about two weeks. When a fix is out, the report is published and you are named, if you like.

Only the newest release gets fixes.

## What counts

- A mod archive that writes outside its own folder when Keel or Keel Manager installs it.
- A Lua mod that gets out of the limits of its Lua: it opens files outside its folder, starts programs or runs native code without calling a function of the engine for it.
- A `mod.ini`, `settings.ini`, content file or profile that makes Keel or its tools run something they should not.
- Another user of the same PC giving orders to a running Keel.
- Keel or Keel Manager going online without permission, or accepting an update it should not.
- Anything wrong with the release files or the way they are made.

## What does not

- **A mod with a DLL can do anything you can.** It is an ordinary program and Keel cannot limit it. That is known, and [players are told](docs/players/safety.md). A particular harmful mod should be reported to the site that offers it; tell us too, so that we can warn people.
- **A Lua mod can call the engine's functions**, and some of those write files, open web pages or change saves. That is known too, and players are told. A new way to limit it is welcome as an ordinary issue.
- A crash caused by a broken mod. That is an ordinary [issue](https://github.com/Lotarcc/keel-tlc/issues/new/choose).
- Problems in the game itself.
