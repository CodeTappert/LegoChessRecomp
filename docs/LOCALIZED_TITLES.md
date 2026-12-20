# LEGO Chess — localized titles

Research gathered 2026-12-20. The supplied English ISO and official 2.06B updater
are the primary evidence; box scans/manuals and game databases are used where the
updater does not name a language.

## What the official 2.06B updater calls the game

The 2.06B updater helper (`run_me.exe` inside `Upgrade206b_int.exe`) carries
translated install/upgrade messages and registry keys. Those strings are the most
direct evidence of the name used for each localized installation.

| Language | Name used by the updater |
|---|---|
| English | LEGO Chess |
| Danish | LEGO Skak |
| German | LEGO Schach |
| Spanish | Ajedrez LEGO |
| French | Le Jeu d'échecs LEGO |
| Italian | LEGO Scacchi |
| Dutch | LEGO Chess (not translated) |
| Norwegian | LEGO Sjakk |
| Swedish | LEGO Chess (not translated) |

The same helper also has registry paths `LEGO ChessFin` and `LEGO ChessPort`,
suggesting Finnish and Portuguese variants (possibly later/regional builds) that
kept the English title in the registry. Those are not listed by the updater's
translated message set.

## Additional languages confirmed outside that helper

| Language | Title | Evidence |
|---|---|---|
| Polish | **LEGO Szachy** | Polish front cover; Internet Archive subject/title data |
| Russian | **LEGO Шахматы** (LEGO Shakhmaty) | Official Russian release title and cover; manual metadata also uses “Шахматы LEGO” (word order swapped) |
| Brazilian Portuguese | No distinct localized title confirmed | PCGamingWiki lists Brazilian Portuguese localization; no localized box title was found in this pass |

## Notes and variants

- **German:** “LEGO Schach” is used by the German Wikipedia article, the German
  1998/99 LEGO software catalogue, LaunchBox, and the updater.
- **Spanish:** “Ajedrez LEGO” is used by the official Spanish instruction manual
  and the updater. Some databases/retail listings use “LEGO Ajedrez”.
- **French:** the updater uses the full “Le Jeu d'échecs LEGO”; the BnF catalogue
  records it as “Jeu d'échecs” (catalogue title, not necessarily box title).
  PCGamingWiki lists “Jeu d'échecs LEGO”; the French Wikipedia article is titled
  “Lego Chess”.
- **Dutch:** the Dutch box says `lego chess` with “Nederlands gesproken”; the
  Dutch manual is titled “LEGO Chess Handleiding”. “LEGO Schaken” appears to be a
  descriptive translation, not the released title.
- **Swedish:** the updater includes Swedish messages but still calls it “LEGO
  Chess”. No separate Swedish title has been verified.
- **Russian:** the archive title and cover use “LEGO Шахматы”; the manual item
  describes it as “Шахматы LEGO”, and the cover slogan uses “LEGO-шахматы”. Treat
  the word order as variant usage rather than a different game.
- **Polish:** the Polish data was reportedly distributed as a language overlay on
  top of the English installation, but the cover and product name are
  “LEGO Szachy”.

## Sources

- [PCGamingWiki — LEGO Chess](https://www.pcgamingwiki.com/wiki/Lego_Chess)
- [LaunchBox — LEGO Chess](https://gamesdb.launchbox-app.com/games/details/145129-lego-chess)
- [BnF catalogue — Jeu d'échecs](https://catalogue.bnf.fr/ark:/12148/cb38437057f)
- [Danish cover and disc scans](https://archive.org/details/legochess_202302)
- [Dutch box scans](https://archive.org/details/lego-chess-dutch)
- [Polish cover](https://archive.org/details/lego-szachy)
- [Italian manual](https://archive.org/details/LEGOChess-manual-EU-IB2G-CHEIT3bw)
- [Spanish manual](https://archive.org/details/LEGOChess-manual-EU-IB2G-CHESP3bw)
- [Dutch manual](https://archive.org/details/LEGOChess-manual-EU-IB2G-CHEDU3bw)
- [Russian manual](https://archive.org/details/LEGOChess-manual-Rus)
- [Official Russian release scans](https://archive.org/details/legochess_202601)
- [German 1998/99 LEGO software catalogue](https://archive.org/details/LEGOMedia-catalog-software-98-99-Ger)

Some covers were downloaded to `research/covers/` for visual verification.
