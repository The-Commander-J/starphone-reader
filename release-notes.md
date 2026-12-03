## Neu in 0.2.6

- **Bücher aus dem Inventar lesen**: Der Reader holt die Textnummer eines Buchs jetzt direkt aus der Spieldatei (z. B. `Starfield.esm`). In 0.2.5 kam die Meldung „not in the strings of Starfield.esm“, weil die Nummer aus dem Speicher des Spiels nicht stimmte.

## Neu in 0.2.5

- **Bücher aus dem Inventar**: Notizen und Bücher (z. B. „Frankenstein“) werden jetzt gefunden und ganz gelesen. StarPhone 1.4.2 erkennt Bücher nicht richtig (es meldet sie als „OTHR“), deshalb liest der Reader den Text jetzt selbst aus den Spieldateien.

## Installation

1. Lade unten unter **Assets** die Datei `StarPhoneReader-….zip` herunter.
2. Entpacke sie in deinen Starfield-Ordner (dort, wo `Starfield.exe` liegt). Der Ordner `Data` aus der ZIP wird dabei mit dem vorhandenen `Data`-Ordner zusammengeführt.
3. Lege deine Bücher (`.epub` oder `.txt`) nach `Data\SFSE\Plugins\StarPhoneReader\books\`. Drei Testbücher sind schon dabei.

Voraussetzungen: SFSE und StarPhone Pro Max.

Mit Mod Organizer 2 oder Vortex: Installiere die ZIP als Mod. Der Mod-Manager erkennt den Ordner `Data`.

## Inhalt der ZIP

```
Data\SFSE\Plugins\StarPhoneReader.dll
Data\SFSE\Plugins\StarPhoneReader\books\Kurzgeschichte.epub
Data\SFSE\Plugins\StarPhoneReader\books\Gutenberg-Probe.txt
Data\SFSE\Plugins\StarPhoneReader\books\Gutenberg-Probe.png
```
