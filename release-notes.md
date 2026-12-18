## Neu in 0.4.6

- **Audiolog stoppen zwischen zwei Sätzen**: Drückst du Stopp in einer Sprechpause, wird das Log jetzt sofort beendet statt erst nach 20 Sekunden. Läuft gerade ein Satz, spricht das Spiel ihn wie bisher zu Ende, danach ist Schluss. Im Log stehen dazu genauere Zeilen mit „audio log:“ und „scene“, damit wir lange Nachlaufzeiten besser nachvollziehen können.

## Neu in 0.4.5

- **Audiolog stoppen, neu gelöst**: Stopp hält das Audiolog jetzt zuerst an. Der gerade gesprochene Satz endet wie gewohnt mit seinem Untertitel, danach wird das Log beendet. So bleibt kein alter Untertitel mehr im Spiel hängen, und die Untertitel der NPCs werden nicht mehr angefasst. Die Versuche aus 0.4.2 bis 0.4.4 (Untertitel ausblenden und neu anzeigen) sind entfernt.

## Neu in 0.4.4

- **Untertitel anderer Sprecher bleiben**: Taucht eine Zeile eines gestoppten Audiologs wieder auf, blendet der Reader sie aus und zeigt danach den Untertitel des NPCs, der gerade spricht, sofort wieder an.

## Neu in 0.4.3

- **Untertitel nach dem Stoppen**: Der Untertitel eines gestoppten Audiologs kam zurück, sobald ein NPC sprach. Der Reader löscht ihn jetzt auch beim Sprecher und blendet ihn sofort wieder aus, falls das Spiel eine Zeile des gestoppten Logs noch einmal zeigt (bis 15 Minuten nach dem Stoppen). Im Log steht dazu jeweils eine Zeile mit „subtitle:“.

## Neu in 0.4.2

- **Ungeöffnet statt gelesen**: Logs, die du noch nie geöffnet hast, tragen jetzt ein durchgestrichenes Auge. Geöffnete Logs haben kein Symbol mehr und sind nicht mehr abgedunkelt.
- **Audiolog stoppen**: Beim Stoppen nimmt der Reader den Untertitel des Spiels sofort vom Bildschirm (Versuch, bitte im Spiel prüfen). Der gerade gesprochene Satz wird vom Spiel weiterhin zu Ende gesprochen.

## Neu in 0.4.1

- **Gelesen-Markierung**: Bereits geöffnete Datenlogs und Audiologs werden etwas dunkler und tragen rechts ein Augen-Symbol.
- **Ohne Herkunft**: Die Angabe Starfield / DLC / Mod ist aus der Liste verschwunden.
- **Reiter wechseln**: In der Kachelansicht der eBooks wechselt → am rechten Rand (in jeder Reihe) zu den Datenlogs. Zurück geht es mit ←, die Auswahl steht dann wieder auf dem zuletzt gewählten Buch.

## Neu in 0.4.0

- **Kategorien**: Oben im Reader stehen jetzt drei Reiter: *eBooks*, *Datenlogs* und *Audiologs* (die beiden letzten aus dem Inventar). In den Listen wechselst du mit ← →. In der Kachelansicht der eBooks drückst du in der obersten Reihe ↑, dann wechseln ← → die Kategorie und ↓ führt zurück zu den Büchern. Der Reader öffnet beim nächsten Mal wieder die zuletzt gewählte Kategorie.
- **Kompakte Liste**: Datenlogs und Audiologs (und die eBooks in der Listenansicht) stehen in einer schmalen Liste mit kleinem Symbol, rund doppelt so viele Einträge auf einmal sichtbar. Neue Funde tragen ein orangefarbenes „NEU“, ein laufendes Audiolog ein blaues „läuft“. Unten stehen voller Titel und Herkunft (Spiel, DLC oder Mod) des gewählten Eintrags.
- **Cursor bleibt**: Nach dem Zurückkehren aus einem Log oder eBook steht die Auswahl wieder auf demselben Eintrag, auch wenn sich die Sortierung inzwischen geändert hat.

## Neu in 0.3.9

- **Aufgesammelt**: Funde öffnen sich jetzt standardmäßig direkt im Reader. Die Option heißt kürzer „Öffnen“ (englisch „Open“) und passt so in den Knopf. Wer lieber nur eine Nachricht möchte, stellt in den Einstellungen „Nachricht“ ein.

## Neu in 0.3.8

- **Tempo**: Der mitlaufende Text ist etwas schneller und passt besser zur Stimme.
- **Ohne Wort-Markierung**: Die Hervorhebung einzelner Wörter ist wieder raus, es wird die ganze Zeile hervorgehoben.
- **Oszilloskop als Standard**: Die Audio-Logs zeigen jetzt zuerst das Oszilloskop. Die Balken gibt es weiter als Option.
- **Ring**: Neue dritte Anzeige mit Balken rund um den Play-Knopf. Der gesprochene Teil wird im Uhrzeigersinn farbig.
- Umschalten mit ← → im Player oder in den Einstellungen unter „Anzeige der Audio-Logs“ (Oszilloskop, Balken, Ring).

## Neu in 0.3.7

- **Lebendigere Audio-Anzeige**: Die Balken folgen jetzt einer nachgebildeten Stimme mit Wörtern, Silben und Pausen. Nach einem Satz wird es kurz still, der Ausschlag geht schnell hoch und sinkt langsam wie bei einem echten Pegelmesser.
- **Mitlesen**: Im Text wird Wort für Wort hell, was gerade gesprochen wird. Das aktuelle Wort ist unterstrichen.
- **Oszilloskop**: Eine zweite Darstellung mit einer leuchtenden Linie. Mit ← → im Player umschalten, oder in den Einstellungen unter „Anzeige der Audio-Logs“.

## Neu in 0.3.6

- **Ohne Text**: Skill-Magazine (z. B. „Mining Monthly“) und andere Bücher ohne eigenen Text stehen nicht mehr in der Inventarliste.
- **DLC- und Creation-Texte**: Der Reader sucht die Texte jetzt in allen Archiven eines DLCs, nicht nur in „… - Localization.ba2“, und entpackt auch LZ4-gepackte Archive.

## Neu in 0.3.5

- **Im Reader öffnen**: Ist das Handy beim Aufsammeln weggesteckt, öffnet sich der Fund jetzt, sobald du das Handy das nächste Mal herausnimmst (vorher erst beim nächsten Öffnen des Readers).

## Neu in 0.3.4

- **Audio-Player**: Play- und Stopp-Symbol sitzen jetzt genau in der Mitte des Knopfs. Der Knopf ist hell wie die Auswahl des Handys statt orange.
- **Aufgesammelt**: Neue Einstellung „Buch, Notiz oder Audio-Log aufgesammelt“: *Nichts*, *Nachricht* (Standard: eine Nachricht im Handy) oder *Im Reader öffnen* (öffnet den Fund sofort, wenn das Handy in der Hand ist, sonst beim nächsten Öffnen des Readers).

## Neu in 0.3.3

- **Bücher aus dem Inventar: Neueste zuerst**: Frisch eingesammelte Bücher, Notizen und Audio-Logs stehen jetzt ganz oben und sind mit „neu“ markiert. Über die Reiter oben lässt sich auf „Name“ umschalten.
- Beim allerersten Öffnen kennt der Reader noch nicht, wann du etwas eingesammelt hast. Dann gilt die Reihenfolge des Spiel-Inventars. Ab dann merkt er es sich.

## Neu in 0.3.2

- **Sortieren nach „Neueste“**: Bücher, die zuletzt in den Ordner kamen, stehen vorn (in der Kachelansicht über die Kachel *Sortieren*, in der Liste über die Reiter).
- **Kein eigener Hintergrund mehr**: Kachelansicht und Audio-Player sind jetzt durchsichtig, dahinter liegt der Hintergrund des Handys.

## Neu in 0.3.1

- **Audio-Logs**: Der Text wird jetzt auch bei „Funk“-Szenen gefunden, wie sie Audio-Logs im Spiel nutzen. Zum Abspielen legt der Reader das Papyrus-Objekt der Szene selbst an, wenn das Spiel noch keins hat. In `StarPhoneReader.log` steht genauer, was gefunden wurde.

## Neu in 0.3.0

- **Audio-Logs abspielen (Versuch)**: Audio-Logs im Inventar haben jetzt ein Lautsprecher-Symbol und öffnen einen eigenen Player mit Wellenform in den Constellation-Farben, Fortschritt, Play/Stopp-Taste und mitlaufendem Text. Enter startet und stoppt die Aufnahme. Die Aufnahme läuft weiter, wenn du den Player verlässt.
- Das Abspielen nutzt die Szene des Spiels. Falls nichts zu hören ist, steht in `StarPhoneReader.log`, was das Spiel geantwortet hat (Zeilen mit „scene“ und „audio log“).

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
