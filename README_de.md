# KMdigi für Windows und Linux

[🇬🇧 English](README.md)

**Bildübertragung, digitale Betriebsarten und Bakenmonitor für den geostationären Satelliten QO-100**

## Überblick

Auf QO-100 können aus ein paar Tönen ganze Bilder werden. Bei **SSTV** siehst du das Bild Zeile für Zeile entstehen, bei **KG-STV** setzt es sich aus digitalen Kacheln zusammen. Mit **RTTY** schreibst du Text über Funk, mit **Wasserfalltext** erscheint dein Gruß direkt im Spektrumverlauf.

Zum Einstieg reicht Empfangsaudio. Die **PSK-Bake** liefert Bakentext, die **Multimedia-Bake** bringt CW-Skimmer-Meldungen, DX-Spots und Bulletins auf den Bildschirm. Die Frequenzmarken im Wasserfall helfen dir beim Abstimmen.

![KMdigi im Modus KG-STV mit Sendebild, empfangenem Testbild und Wasserfall](docs/screenshots/kg-stv.png)

## Betriebsarten

| Betriebsart | Modus | Funktion |
| --- | --- | --- |
| RTTY | 45,45 Bd | standard Amateurfunk RTTY  |
| FT4/8 | FT4, FT8 | Schwachsignalbetrieb mit UTC-Slots und automatischer QSO-Abfolge |
| SSTV | | Bilder analog übertragen |
|      | Martin-1 | |
|      | Martin-2 | |
|      | Scottie-1 | |
|      | Scottie-2 | |
| KG-STV | | Bilder digital übertragen |
|      | MSK | |
|      | 4L-FSK | |
|      | 8APSK 6000 bps | neue sehr schnelle Betriebsart |
|      | QPSK  4410 bps | neue schnelle Betriebsart|
| Wasserfalltext |  | im Wasserfall schreiben |
| QO100-PSK-Bake | Decoder | Dekodiert Text der AO-40 Bake |
| QO100-MM-Bake  | Decoder | Decodiert Infos der QO100 MM Bake |

## Installation

Lade die passende Datei von den [GitHub-Releases](https://github.com/dj0abr/KMdigi/releases) herunter.

- **Windows (64 Bit)** – `setup.exe` ausführen und dem Installer folgen.
- **Linux (x86_64, glibc ab 2.35)** – `KMdigi-x86_64.AppImage` speichern und einmal ausführbar machen.

  ```bash
  chmod +x KMdigi-x86_64.AppImage
  ```

## Start der Software

**Windows:** Öffne **KMdigi** mit Doppelkick.

**Linux:** Starte unter Linux das AppImage per Doppelklick.

Falls KMdigi beim Doppelklick nicht startet, öffne ein Terminal im Ordner der AppImage-Datei und versuche diesen Befehl.

```bash
./KMdigi-x86_64.AppImage --appimage-extract-and-run
```

**minimal erforderliche Grundeinstellung:**

Wähle unter **Setup → Einstellungen … → Audio** die Audio-Geräte (meist werden das USB Geräte sein) und oben unter **Modul** die Betriebsart. KMdigi speichert die Auswahl.

## Sat-Tracker

Gib unter **Setup → Einstellungen … → Beobachterstandort** Breitengrad, Längengrad und Höhe ein. Der **Sat-Tracker** rechnet mit dem gespeicherten Standort. Wähle einen Satelliten und die Mindestelevation für die Überflugprognose. Der Tracker zeigt Azimut, Elevation, Entfernung, radiale Geschwindigkeit und die Zeiten des laufenden und nächsten Überflugs. Die Berechnung läuft beim Tabwechsel weiter. Die Bahndaten von CelesTrak und AMSAT werden automatisch aktualisiert. Pro Satellit zählt die jüngste gültige Bahnepoche.

Mit **Auswahl** suchst du nach Name, Alias oder NORAD-Nummer und schränkst die Treffer nach Funknutzung, Betriebsart und den Bändern für Uplink, Downlink oder Bake ein. Der Sat-Tracker zeigt den gewählten Satelliten fett an und übernimmt ihn für die Berechnung und die Weltkarte. Die **Transponder-Infos** unter den Überflügen zeigen seine veröffentlichten Frequenzen und Betriebsarten.

Der Tab **Weltkarte** zeigt die aktuelle Position, Bodenspur und Ausleuchtzone des im Sat-Tracker ausgewählten Satelliten. Zoome in die Karte hinein und doppelklicke auf deinen Standort, um Breitengrad und Längengrad zu setzen. Die gespeicherte Höhe bleibt erhalten.

## Hardware und Audioanschluss

### Funkgerät am Beispiel des IC-9700

Verbinde den IC-9700 per USB mit dem Rechner. Wähle sein USB-Audiogerät für **Aufnahme** und **Wiedergabe**. Am Funkgerät die USB-Audioausgabe auf **AF** stellen, für Sendebetrieb in **USB-D** den Eingang **DATA MOD** auf **USB**. Die Sendetaste (PTT) kannst du über CAT, am Funkgerät oder extern bedienen. Für QO-100 brauchst du passende Frequenzumsetzer. [Icom-Handbuch](https://icomuk.co.uk/files/icom/PDF/productManual/IC-9700_ENG_Basic_6.pdf)

### SDR über eine virtuelle Soundkarte

Leite das USB-Audio aus dem SDR über ein virtuelles Audiogerät an KMdigi. Unter Windows etwa **CABLE Input** im SDR und **CABLE Output** als Aufnahme in KMdigi wählen. Unter Linux den **Monitor** eines virtuellen PipeWire- oder PulseAudio-Ausgangs aufnehmen. Für reinen Empfang die Wiedergabe auf **Deaktiviert** stellen. [VB-CABLE](https://vb-audio.com/Cable/)

![Audio-Einstellungen in KMdigi mit Aufnahme und Wiedergabe](docs/screenshots/audio-einstellungen.png)

### Empfangsaudio für Dekodertests aufzeichnen

1. Vor dem Satellitenüberflug **Audio → WAV aufnehmen …** wählen und die Datei benennen. Nach dem Überflug **Aufnahme beenden** wählen.
2. Zum Testen das gewünschte Modul wählen und die Datei über **Audio → WAV als RX-Quelle öffnen …** laden. Dekoder und Wasserfall erhalten die Aufnahme in Echtzeit. Der Sendebetrieb ist in dieser Zeit deaktiviert.
3. Am Dateiende bleiben die Ergebnisse sichtbar. Für einen weiteren Durchlauf öffne die Datei erneut. Mit **Live-Empfang wiederherstellen** wechselst du zurück zum Audiogerät.

KMdigi speichert das Empfangssignal im Format **WAV, 12 kHz, Mono, 16-Bit-PCM**. Dateien in diesem Format lassen sich auch bei deaktivierten Audiogeräten abspielen.

### Transceiversteuerung für FT4/FT8

Das Linux-AppImage enthält Hamlib mit `rigctld`. Für andere Linux-Builds installierst du Hamlib separat (Debian und Ubuntu: `libhamlib-utils`). Unter Windows kannst du das [Hamlib-Paket für 64 Bit](https://github.com/Hamlib/Hamlib/releases) entpacken und im **Setup → Einstellungen … → Transceiver** die Datei `rigctld.exe` auswählen. Unter Linux genügt ein `rigctld` im Suchpfad.

Öffne den Tab **Transceiver**, lade die Liste und wähle dein Modell, zum Beispiel **Icom IC-9700 (3081)**. Wähle unter **Geräteanschluss** den erkannten CAT-/CI-V-Port, etwa `/dev/ttyUSB0`, `/dev/ttyACM0` oder `COM3`, und stelle die Baudrate passend zum Funkgerät ein. Über **Ports aktualisieren** kannst du neu angeschlossene Geräte erfassen. Eigene Pfade und bei Netzwerkgeräten je nach Hamlib-Treiber auch `Adresse:Port` lassen sich direkt eingeben. Aktiviere die Transceiversteuerung und bestätige mit **OK**. KMdigi startet `rigctld` lokal.

Beim Start und bei einer Bandwahl im Modul **FT4/8** stellt KMdigi die Frequenz am aktuellen VFO und die im Setup gewählte CAT-Betriebsart ein. Für Icom **USB-D** ist **USB-D / DATA-U (PKTUSB)** die Vorgabe. Für Geräte ohne USB-DATA lässt sich **USB** wählen. Die vom Gerät ausgelesenen Werte stehen in der Statusleiste. Für **QO-100** trägst du im Setup die Frequenz in Hz ein, die dein Funkgerät mit dem angeschlossenen Umsetzer tatsächlich einstellen soll.

### PTT über CAT

Aktiviere im Tab **Transceiver** zusätzlich **PTT über CAT**, damit KMdigi den Sender in allen sendefähigen Modi über `rigctld` tastet. Für normales Senden wartet KMdigi auf die CAT-Quittung. Bei FT4/FT8 wird der Befehl vor dem UTC-Slot abgeschickt und der Audiostart folgt dem Slotplan. Eine vorgeschaltete Wasserfall-ID gehört zur selben Tastung. KMdigi schaltet erst nach dem Leeren der Audioausgabe einschließlich der Ausgabepufferzeit auf Empfang.

### Lokale SDR-Steuerung per UDP

Binde den UDP-Empfänger deines SDR-Programms an `127.0.0.1:37028`. KMdigi sendet unabhängig von den Hamlib-Einstellungen an diese feste lokale Adresse.

KMdigi sendet jeweils ein kompaktes UTF-8-JSON-Objekt pro Datagramm. Beim Start sendet KMdigi die gespeicherte Frequenz des zuletzt verwendeten FT4/FT8-Untermodus. Auch bei einer Bandwahl sendet KMdigi die Frequenz in Hz, zum Beispiel `{"frequency_hz":144174000}`. Bei QO-100 erhält das SDR die angezeigte Downlink-Frequenz `10489540000` Hz.

In allen sendefähigen Modi sendet KMdigi `{"ptt":true}` vor dem Sendeton und `{"ptt":false}` nach dem Leeren des Ausgabepuffers. Das SDR kann jedes Feld unabhängig anwenden. Eine Rückmeldung ist nicht erforderlich.

## Betriebsarten

Für die Frequenz gilt der [Schmalband-Bandplan](https://amsat-dl.org/en/p4-a-nb-transponder-bandplan-and-operating-guidelines/).

### RTTY

Text senden und empfangen. Die beiden Töne auf **2125 Hz (Mark)** und **2295 Hz (Space)** legen. Zum Senden **Senden beginnen** wählen und Text eingeben.

Das RTTY Modem ist bidirektional: die vom Satelliten zurückgesandten Töne werden sofort wieder dekodiert. Man sieht also das Echo der eigenen Eingaben.

### FT4/8

Wähle im Modul **FT4/8** zwischen **FT4** und **FT8**. Ein Klick auf eine anklickbare Station im Empfangsfenster startet einen Anruf.

Im **Auto-Modus** beantwortet KMdigi wahlweise fremde CQ-Rufe und Direktanrufe oder ruft selbst wiederholt CQ. Nach einem QSO bleibt der Auto-Modus aktiv.

### SSTV

Ein Bild öffnen, das Sendeformat (Martin-1 usw.) wählen und **Senden** drücken. Beim Empfang den **Synchronton auf 1200 Hz** abstimmen und den Audiobereich bis **2300 Hz** durchlassen.

Vor dem Senden kann man Text dem Bild überlagern. Außer den Rufzeichen auch noch bis zu 5 freie Texte. Damit kann man ein ganzes QSO zusammenstellen. Siehe Menü: Bild, Textoverlay

### KG-STV

Zum Senden Bild öffnen, Rufzeichen eintragen und die herkömmlichen Betriebsarten **MSK**, **4L-FSK** wählen, oder die neuen High-Speed Betriebsarten 8APSK oder QPSK wählen. Diese neuen Betriebsarten haben eine robuste Modulation und FEC und sind für zuverlässige Bildübertragung besonders geeignet.
Beim Empfang von MSK oder 4L-FSK kann KMdigi die Modulation automatisch erkennen. Die Signalmitte auf **1500 Hz** legen, die äußeren Sollmarken liegen bei **1200 und 1800 Hz**.
Bei 8APSK oder QPSK ist knapp links vom Signal ein Hilfsträger, den man in den Bereich 100 bis 500 Hz abstimmen sollte. Ein stehendes Konstellationsdiagramm zeigt wenn der Empfänger eingerastet ist.

### Wasserfalltext

Kurze Grüße werden direkt im Wasserfall lesbar. Gib bis zu **24 Zeichen** ein und wähle **Senden**. Beim Empfang das Signal im markierten Bereich von etwa **525 bis 2475 Hz** halten.

### QO-100-PSK-Bake

Die PSK-Bake bei **10489,750 MHz** suchen und ihre Mitte im USB-Audio auf **1500 Hz** legen. Nach etwa **20 Sekunden** wertet KMdigi das erste Audiofenster aus.

### QO-100-MM-Bake

Suche die Multimedia-Bake bei **10489,9935 MHz**. Stimme so ab, dass im USB-Audio der **Hilfsträger bei 100 Hz** und die **8APSK-Datenmitte bei 1500 Hz** liegen. Das Audiofilter sollte etwa **60 bis 2940 Hz** durchlassen, damit der Hilfsträger erhalten bleibt.

![MM-Bakenmonitor mit 100-Hz-Hilfsträger und 1500-Hz-Datenmarke bei einem lokalen Testsignal](docs/screenshots/mm-bake.png)

*Abstimmbeispiel mit lokalem Testsignal.*

## Lizenzen

Die Module führen ihre Lizenztexte im Quellbaum.

- **MIT** – [KG-STV](kgstv/LICENSE)
- **GPL-3.0-or-later** – [SSTV](sstv/LICENSE), [Wasserfalltext](wftext/LICENSE), [HS-Modem](hsmodem/LICENSE), [MM-Bake](mmbake/LICENSE)
- **GPL-3.0-only** – [PSK-Bake](pskbake/third_party/qo100-psk/COPYING)

[Technische Dokumentation und Build-Anleitung](gui/README.md)
