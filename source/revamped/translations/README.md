# Revamped translations

MO2's translation files (`organizer_<language>.qm`) predate MO2 Revamped, so
they do not translate text added by Revamped or the Revamped plugins.
`revamped_<language>.ts` supplies those strings for Spanish, German, French,
Italian, Brazilian Portuguese, Russian, Czech, Hungarian, Dutch, Polish, Swedish,
Turkish, Ukrainian, Simplified and Traditional Chinese, Japanese and Korean. Czech and
Hungarian have no file of MO2's and Swedish only a few, so theirs hold every text.
A new text has to be added to all of them (`translations_test` checks it). The
installer's texts are in `installer/InstallerText.cs` and `installer/texts/`.

- Application strings use their usual Qt context and are only listed when the
  original MO2 file for that language does not translate them.
- Plugin strings use one context per plugin (`_TR_CONTEXT` in the plugin, or
  `EldenRingArchiveInstaller` for the archive installer). The source text is
  English and is passed to `QCoreApplication.translate()`.

Edit the files with Qt Linguist or any text editor. `Build-Release.ps1`
compiles them with `lrelease` into `translations/revamped_<language>.qm`, and
MO2 installs that translator together with its own when the interface language
is set or changed. Keep every `%1`, `%n` and `{name}` placeholder from the
source text.

The New instance wizard builds its widgets in code (`createinstancedialogui.cpp`) but keeps the Designer file's `CreateInstanceDialog` context. `lupdate` lists those strings under `Ui::CreateInstanceDialog`; add them here under `CreateInstanceDialog`.
