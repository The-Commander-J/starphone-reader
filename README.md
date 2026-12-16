# StarPhone Reader

Ein eBook-Reader als App für die Starfield-Mod [StarPhone Pro Max](https://www.nexusmods.com/starfield/mods/18959).
Er liest **EPUB** (ohne DRM) und **TXT** und zeigt Cover, Inhaltsverzeichnis, Lesefortschritt und Lesezeichen.
Außerdem öffnet er die Bücher und Notizen, die man im Spiel bei sich trägt.

Die App ist ein eigenes SFSE-Plugin (`StarPhoneReader.dll`). Sie nutzt die App-Schnittstelle des Handys
([`include/StarPhoneAPI.h`](include/StarPhoneAPI.h), aus dem
[Repo der Mod](https://github.com/Stevenzsc/starfield-phone) übernommen).

## Voraussetzungen

- Starfield mit [SFSE](https://www.nexusmods.com/starfield/mods/106)
- StarPhone Pro Max (mit ihren eigenen Voraussetzungen)

## Installation

Lade unter [Releases](https://github.com/The-Commander-J/starphone-reader/releases/latest) die Datei
`StarPhoneReader-….zip` herunter und entpacke sie in den Starfield-Ordner (dort, wo `Starfield.exe` liegt). Mit
MO2 oder Vortex installierst du die ZIP einfach als Mod. Danach sieht es so aus:

```
Data\SFSE\Plugins\StarPhoneReader.dll
Data\SFSE\Plugins\StarPhoneReader\books\      <- hierhin kommen deine Bücher
```

## Bücher hinzufügen

- Lege `.epub`- und `.txt`-Dateien nach `Data\SFSE\Plugins\StarPhoneReader\books\`. Unterordner sind erlaubt
  (bis zu drei Ebenen tief).
- **Cover:** EPUBs bringen ihr Cover selbst mit. Für TXT-Dateien (oder um ein EPUB-Cover zu ersetzen) lege ein Bild mit
  demselben Namen daneben: `Mein Buch.txt` + `Mein Buch.jpg` (oder `.png`). Bücher ohne Bild bekommen ein schlichtes,
  farbiges Cover.
- TXT-Dateien dürfen UTF-8, UTF-16 (mit BOM) oder Windows-1252 sein. Zeilen wie `Kapitel 3`, `Chapter IV` oder `Prolog`
  werden zu Kapiteln im Inhaltsverzeichnis. Texte von Project Gutenberg werden erkannt (Titel, Autor, ohne Lizenztext).
- Neue Bücher erscheinen nach **Bibliothek neu einlesen** in der App, ohne Neustart des Spiels.

## Bedienung

| Ansicht | Tasten |
|---|---|
| Bibliothek (Kacheln) | Cover im Raster: 3 pro Reihe, bei breiterem Bildschirm 4 oder 5 (folgt `screen_aspect` in PhoneTest.ini). Pfeiltasten wählen, Enter öffnet die Buchseite, Zurück verlässt die App. Unten steht das gewählte Buch mit Autor und Fortschritt. Am Ende: *Sortieren* (zuletzt gelesen, Titel, Autor, Neueste), *Neu einlesen*, *Einstellungen*. ↑ in der obersten Reihe führt zu den Kategorie-Reitern. |
| Bibliothek (Liste) | Hoch / Runter wählen, Enter öffnet die Buchseite. Oben: *Weiterlesen* und die Sortierung (Zuletzt / Titel / Autor, mit Links / Rechts) |
| Buchseite | Cover, Fortschritt, *Lesen*, *Inhaltsverzeichnis*, *Lesezeichen*, *Von vorn beginnen* |
| Lesen | **Links / Rechts blättern**, Hoch / Runter scrollen, **Enter öffnet das Menü**, Zurück zur Buchseite |
| Menü | Schriftgröße (A- bis A++), Lesezeichen setzen / entfernen, Inhaltsverzeichnis, Lesezeichen, *Springe zu Prozent* |

Der Fortschritt wird bei jedem Umblättern gespeichert (für alle Charaktere gleich). Das zuletzt gelesene Buch steht
auf Wunsch auf dem Startbildschirm des Handys („Dune · 42 %“).

**Kategorien:** Oben stehen die Reiter *eBooks*, *Datenlogs* und *Audiologs*; ← → wechselt (in der Kachelansicht → am rechten Rand oder ↑ auf die Reiter). Noch nie geöffnete Logs tragen ein durchgestrichenes Auge. Datenlogs und Audiologs kommen aus dem Inventar und stehen in einer kompakten Liste. Nach dem Zurückkehren steht der Cursor wieder auf demselben Eintrag.

**Bücher aus dem Inventar:** liest die Bücher und Notizen, die der Charakter trägt, mit dem Text des Spiels.

**Audio-Logs:** Audio-Logs im Inventar haben ein Lautsprecher-Symbol. Sie öffnen einen Player: Enter startet und stoppt die Aufnahme (das Spiel spielt dafür die Szene des Logs ab), dazu läuft eine Wellenform und der gesprochene Text mit. Die Zeiten sind geschätzt. Zurück verlässt den Player, die Aufnahme läuft weiter.
Bücher aus Mods ohne `.strings`-Dateien kann das Handy nicht lesen.

**SolNet:** Die App schreibt die Seite *eBook-Bibliothek* (`Data\SFSE\Plugins\PhoneTest\web\ebook_library.json`).
Sie erscheint ab dem nächsten Spielstart in SolNet unter *Weitere Seiten*, und ihre Links öffnen die Bücher direkt.
Andere Seiten können ebenso verlinken: `app:commanderj.reader/book/<Dateiname oder Pfad im books-Ordner>`.
In den Einstellungen lässt sich das abschalten.

Die Kachelansicht ist eine Canvas-Seite: Die App zeichnet das Bild selbst, mit den Schriften des Handys (Bahnschrift,
Segoe Fluent Icons). Die Liste ist die klassische Ansicht des Handys.

**Einstellungen** (in der App oder unter *Einstellungen > App-Einstellungen* des Handys): Ansicht der Bibliothek
(Kacheln / Liste), Schriftgröße, Sprache
(Automatisch / Deutsch / English), Fortschritt auf dem Startbildschirm, SolNet-Seite, Bibliothek neu einlesen.

## Grenzen

- Kein PDF (geplant als Stufe 2), kein DRM-geschütztes EPUB, keine Bilder innerhalb der Kapitel.
- Die Handy-Tastatur kennt nur A–Z, 0–9 und Leerzeichen: daher keine Volltextsuche.
- Das Handy nimmt höchstens 8 Fremd-Apps auf.

## Bauen (Windows)

Benötigt: Visual Studio 2022 (C++-Workload) und [xmake](https://xmake.io) 3.0 oder neuer.

```
git clone --recursive https://github.com/The-Commander-J/starphone-reader
cd starphone-reader
xmake config -y --mode=releasedbg --toolchain=msvc
xmake build StarPhoneReader
```

Die DLL liegt danach unter `build\windows\x64\releasedbg\`. Mit `xmake install` (und der Umgebungsvariable
`XSE_SF_GAME_PATH` = Starfield-Ordner, oder `XSE_SF_MODS_PATH` = MO2-Mods-Ordner) wird sie direkt ins Spiel kopiert.

Tests (laufen ohne Spiel):

```
xmake build ReaderTest
xmake run ReaderTest %CD%\test\data %TEMP%\reader-scratch
```

Die Testbücher in `test/data` erzeugt `py -I tools/make_samples.py test/data`. Sie eignen sich auch zum
Ausprobieren im Spiel. GitHub Actions baut bei jedem Push die DLL, lässt die Tests laufen und lädt ein fertiges
Paket (`Data\...`) als Artefakt hoch.

## Aufbau

```
include/StarPhoneAPI.h   Schnittstelle des Handys (Version 1)
src/plugin.cpp           SFSE-Plugin: holt die API, registriert die App, Worker-Thread
src/core/                ohne Spiel-Header, daher testbar:
  zip.*                  ZIP lesen (zlib)
  markup.*               XML-/XHTML-Tokenizer, XHTML zu Absätzen
  book.*                 EPUB 2/3 (OPF, Spine, nav/NCX, Cover), TXT, Bücher aus dem Spiel
  image.*                Cover dekodieren und verkleinern (stb_image), Ersatz-Cover
  canvas.*               Zeichnen der Kachelansicht (stb_truetype)
  app.*                  die App: Seiten als JSON, Tasten, Fortschritt, Lesezeichen, Einstellungen
test/reader_test.cpp     Tests mit einem simulierten Handy
tools/make_samples.py    erzeugt die Testbücher
```
