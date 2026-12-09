# KMdigi

KMdigi ist die gemeinsame Qt-Oberfläche für die Amateurfunkmodule KMrtty, KMsstv, KMkgstv, KMhsmodem, KMwaterfalltext, KMpskbake, KMmmbake und libft8. Die Betriebsart lässt sich bei offenem Audiogerät wechseln. KMdigi startet das Audio mit den gespeicherten Geräten automatisch. Über **Setup → Einstellungen … → Audio** lassen sich Eingang und Ausgang wechseln oder nach einem Audiostartfehler erneut öffnen. RTTY erzeugt erst nach **Senden beginnen** Sendetöne und verarbeitet dann die Eingaben im Sendefeld. Bei SSTV ein Bild öffnen oder ablegen, das Format wählen und **Senden** drücken. Qt lädt die Vorschau und passt sie proportional an die verfügbare Fläche an. Die Vorschau ist auch verfügbar, wenn sich kein Audiogerät öffnen lässt. Beim Senden lädt libKMsstv die ausgewählte Datei und bereitet sie für die Übertragung vor. Das Ende eines SSTV-Empfangs zeigt das GUI anhand der Endemeldung des Modems an.

Unter **Setup → Einstellungen … → Oberfläche** lässt sich zwischen **Deutsch** und **English** wählen. Mit **OK** übernimmt und speichert KMdigi die Sprache.

Der Regler **RX-Pegel** steht im Tab **Digitale Betriebsarten** rechts neben dem **Sendepegel**. Er liest und ändert bei laufender Aufnahme den Systempegel des Aufnahmegeräts. Das wirkt auch auf andere Anwendungen, die dasselbe Aufnahmegerät verwenden. Unter Linux verwendet KMdigi dafür PulseAudio oder die PulseAudio-Schnittstelle von PipeWire, unter Windows den WASAPI-Systemmixer. Der Regler **Sendepegel** zeigt 0 bis 100 % des Wiedergabepegels der gewählten Betriebsart.
Bei 100 % verwendet KMdigi 250 % für 8APSK und QPSK, 140 % für MSK und 4L-FSK
sowie 55 % für RTTY und SSTV. Werte dazwischen skalieren den jeweiligen Pegel linear.
Die Verstärkung erfolgt im Gleitkomma-Wiedergabestrom. Der Wasserfall zeigt das von libKMaudio berechnete Empfangsspektrum mit den Sollfrequenzen der Betriebsart. Nach einem Stoppsignal kann bereits gepuffertes Audio kurz nachlaufen. Beim RTTY-Sendestopp verwirft `libKMrtty` wartenden Text und Sendesymbole. Der Empfang läuft weiter.

Für **Wasserfalltext** die Betriebsart im Modulfeld wählen, einen Sendetext
mit bis zu 24 Zeichen eingeben und **Rasterzeile** sowie **Textpegel**
einstellen. Die Rasterdauer reicht von 100 bis 400 ms in 20-ms-Schritten.
Der Textpegel skaliert das erzeugte Signal, der Sendepegel oben die
Audioausgabe. Bei gestartetem Audio mit aktivierter Wiedergabe beginnt
**Senden** die Übertragung. Sie endet automatisch oder per **Senden stoppen**.
Der Empfangswasserfall zeigt die Schrift von links nach rechts und verwendet ein
64-ms-FFT-Fenster mit 20 ms zwischen den angezeigten Zeilen. Unter **Setup → Einstellungen … → Oberfläche**
lässt sich die Kombination zweier FFTs pro Betriebsart ein- oder ausschalten.
Bei Wasserfalltext ist sie standardmäßig aus.

**Wasserfall-ID** in der oberen Leiste kündigt RTTY-, SSTV- und KG-STV-Sendungen
als Wasserfalltext an, etwa `KMDIGI SSTV MARTIN1`, `KMDIGI KG-STV MSK` oder
`KMDIGI RTTY`. Die Kennung verwendet 100 ms pro Rasterzeile. Danach startet
die eigentliche Sendung automatisch. **Stopp** während der Kennung bricht die
gesamte Sendung ab. Im Modus Wasserfalltext ist die Checkbox deaktiviert.

Für **QO100-PSK-Bake** den Empfänger so abstimmen, dass die Bake im USB-Audio
etwa bei 1500 Hz liegt. Beim Wechsel in den Modus beginnt der Empfang.
Geprüfte Bakenrahmen erscheinen fortlaufend im Textfeld. Das erste Audiofenster wird
nach 20 Sekunden ausgewertet. Der Modus dient dem Empfang.

Für **QO100 MM-Bake** den Empfänger mit USB und ausreichend breitem Durchlass
auf die Multimedia-Bake abstimmen. Die Sollmarken liegen bei 100 Hz für den
Piloten und 1500 Hz für die 8APSK-Datenmitte. Das nominale Datenband reicht
von etwa 60 bis 2940 Hz. CW-Skimmer und DX-Cluster erscheinen
links, vollständig geprüfte Bulletins rechts. Über **Vergrößern** lässt sich
das aktuelle Bulletin separat lesen. Neben Spektrum und Wasserfall zeigt
die Konstellation die empfangenen I/Q-Symbole und den Synchronisationsstatus.

## Einstellungen

KMdigi speichert Audio-Geräte, Betriebsart, Sendepegel und Fenstergeometrie im Benutzerprofil sowie KG-STV-Rufzeichen, Sende- und Empfangsmodulation, SSTV-Sendeformat, Rasterdauer und Textpegel für Wasserfalltext sowie Wasserfall-ID, Wasserfallgrenzen und FFT-Mittelung. Die Wasserfallgrenzen **Min** und **Max** werden pro Betriebsart gespeichert.
Innerhalb von KG-STV hat jede Empfangsmodulation eigene Werte. Beim Wechsel
stellt KMdigi das zugehörige Wertepaar wieder her. Beim ersten Aufruf eines
Profils dienen die bisherigen globalen Werte als Ausgangspunkt.
Das Rufzeichen wird bei der Eingabe gespeichert. Ein leeres Feld löscht das gespeicherte Rufzeichen.

Alle Einstellungen verwenden dieselbe Qt-`QSettings`-Ablage für `lwkit/KMdigi`. Die Schlüssel stehen in [`src/settings.hpp`](src/settings.hpp). Neue Einstellungen erhalten einen Schlüssel in der passenden Gruppe und einen Standardwert beim Laden. Moduloberflächen binden ihre Werte in `ModePage::bindSettings` an. Auswahllisten speichern mit `settings::bindChoice` den Wert des Eintrags aus `itemData()`.

## Sat-Tracker

Unter **Setup → Einstellungen … → Beobachterstandort** gibst du die Koordinaten ein. KMdigi speichert Standort, Satellit und Mindestelevation in den Einstellungen. Für den angezeigten Beobachterstandort zeigt er die aktuelle Position relativ zur Station sowie Beginn, höchste Elevation und Ende der Überflüge an. Bei einem geostationären Satelliten oberhalb der Mindestelevation erscheint der Hinweis auf durchgehende Sichtbarkeit. Der Worker läuft ab Programmstart bis zum Schließen und berechnet die Position auch bei geöffnetem Digital-Tab.

Der Tracker prüft beim Programmstart und während der Laufzeit automatisch, welche Bahndaten nachgeladen werden müssen. Er ruft den Amateurfunk-Datensatz von CelesTrak höchstens alle sechs Stunden ab und das tägliche AMSAT-Bulletin höchstens alle 24 Stunden. Für jede NORAD-ID verwendet er die gültigen Bahnelemente mit der jüngsten Epoche und zeigt ihre Quelle im Tab an. Die getrennten Caches liefern bei einem Abruffehler weiterhin die zuletzt verwendbaren Daten. [CelesTrak-GP-Daten](https://celestrak.org/NORAD/documentation/gp-data-formats.php) · [AMSAT-Bulletin](https://newark192.amsat.org/gpdata/current/)

Der CMake-Build bindet `libsgp4` v3.0 statisch ein. Für den ersten Bau wird das gepinnte Quellarchiv benötigt. Für den Online-Abruf benötigt Qt zur Laufzeit ein funktionierendes TLS-Backend.

### Filter für die Satellitenauswahl

Unter **Auswahl** stehen die Suchfelder aus SatOrbit zur Verfügung. Name, Alias oder NORAD-Nummer, Funknutzung, Betriebsart sowie die Bänder für Downlink, Uplink und Bake oder Telemetrie lassen sich kombinieren. Sind beide Arten der Funknutzung gewählt, reicht eine davon aus. Betriebsart und Bänder müssen innerhalb desselben veröffentlichten Funkprofils zusammenpassen. Die Ergebnisliste enthält die Satelliten mit verfügbaren Bahndaten aus dem SatOrbit-Katalog. Bestätigte Wiedereintritte und Satelliten mit ausschließlich inaktiven Funkprofilen sind ausgeblendet.

**AFU in der nächsten Stunde** zeigt Satelliten der Kategorie **AFU-Funkbetrieb**, die am Beobachterstandort in den nächsten 60 Minuten mindestens einmal über 20° Elevation liegen. Satelliten, die bereits über 20° stehen, erscheinen ebenfalls. Die Ansicht aktualisiert sich bei geöffnetem Dialog jede Minute. Ein weiterer Klick schaltet zurück zu den zuvor eingestellten Filtern.

Unter den Überflügen zeigt **Transponder-Infos** die veröffentlichten Funkprofile des ausgewählten Satelliten mit Uplink, Downlink, Bakenfrequenz und Betriebsart. Angaben wie Modulation, CTCSS, Inversion und der veröffentlichte Status erscheinen, wenn sie im Katalog vorliegen.

Die mitgelieferten Katalog- und Funkprofildaten stammen aus SatOrbit. Die JSON-Dateien enthalten die Verweise auf die Datenquellen. Dazu gehören die Amateurfunk-Satellitendatenbank von AMSAT, die Betreiberdaten und die unter CC BY-SA 4.0 veröffentlichten SatNOGS-Daten. [AMSAT](https://www.amsat.org/amateur-satellite-index/) · [SatNOGS DB](https://wiki.satnogs.org/DB) · [CC BY-SA 4.0](https://creativecommons.org/licenses/by-sa/4.0/)

### Weltkarte

Der Tab **Weltkarte** zeigt den im Sat-Tracker ausgewählten Satelliten und den eingestellten Beobachterstandort. KMdigi merkt sich die Auswahl zwischen **Vektorkarte** und **Satellitenbild** für den nächsten Start. Die Bodenspur umfasst je eine halbe Umlaufbahn vor und nach der aktuellen Position. Die zurückgelegte Strecke ist gestrichelt. Die Ausleuchtzone entspricht dem geometrischen Horizont bei 0° Elevation.

Zoome bis auf die gewünschte Region hinein und doppelklicke auf einen Kartenpunkt, um ihn als Beobachterstandort zu speichern. KMdigi übernimmt Breiten- und Längengrad direkt für die Sat-Berechnung. Unter **Setup → Einstellungen … → Beobachterstandort** kannst du weiterhin alle Koordinaten und die Höhe bearbeiten.

Die Offline-Kartendaten stammen aus SatOrbit. Die Vektorkarte verwendet Natural Earth aus World Atlas 2.0.2. Das Satellitenbild zeigt das Blue-Marble-Komposit vom August 2004. Bildnachweis NASA Earth Observatory und Reto Stöckli (NASA Goddard Space Flight Center). [Natural Earth](https://www.naturalearthdata.com/about/terms-of-use/) · [NASA Blue Marble](https://science.nasa.gov/earth/earth-observatory/blue-marble-next-generation/base-topography-bathymetry/)

## UDP-Verbindungen

KMdigi startet den Thread von libKMaudio mit `startUdpControl()`. Die GUI-Klasse `AudioInterface` sendet über `UdpRxTx` alle Geräteabfragen, Einstellungen und Steuerbefehle an `127.0.0.1:47126`. Der Audiothread verarbeitet die Befehle und sendet Soundkartenliste, Antworten, FFT und Status an `127.0.0.1:47127`. Das [Audio-UDP-Protokoll](../audio/README.md#steuerung-für-austauschbare-oberflächen) beschreibt den Start und alle Nachrichten für ein anderes GUI.

libKMaudio sendet das Empfangs-PCM direkt an das aktive Modem auf `127.0.0.1:47120`. RTTY, SSTV, KG-STV mit HSmodem und Wasserfalltext senden Sende-PCM an libKMaudio auf `127.0.0.1:47121`. Beim Moduswechsel gibt das bisherige Modem seinen Empfangsport frei. Wasserfalltext verwendet nur den Wiedergabeport.

Im RTTY-Modus startet KMdigi den Worker mit `startUdpControl()`. Der GUI-Adapter sendet Konfiguration, Sendesteuerung und Text über `UdpRxTx` an `127.0.0.1:47122`. Antworten, Empfangstext und Status kommen auf `127.0.0.1:47123` an. [RTTY-UDP-Protokoll](../rtty/README.md#steuerung-aus-kmdigi-und-anderen-oberflächen)

Im SSTV-Modus startet KMdigi den libKMsstv-Steuerthread mit `startUdpControl()`. Befehle zur Konfiguration und Sendesteuerung gehen an `127.0.0.1:47128`. Antworten, Bilddatagramme und Status kommen auf `127.0.0.1:47124` an. [SSTV-UDP-Protokoll](../sstv/README.md#steuerung-aus-kmdigi-und-anderen-oberflächen)

Im Modus **KG-STV** stehen TX- und RX-Bild nebeneinander. Zum Senden ein PNG-, JPEG- oder BMP-Bild öffnen oder ablegen, das Rufzeichen eingeben, unter **TX-Modulation** MSK oder 4L-FSK einstellen und **Senden** wählen. Standard ist MSK. Beide Sendemodi nutzen NORM-Codierung und schneiden das Bild mittig auf 4:3 zu. Die RX-Modulation lässt sich auch bei laufendem Audio auf Automatisch, MSK oder 4L-FSK umschalten. Während der Sendung ist die Auswahl gesperrt. Befehle gehen an `127.0.0.1:47129`. Bilddaten, Antworten und Status kommen auf `127.0.0.1:47125` an. Die PCM-Ports sind 47120 und 47121. [KG-STV-UDP-Protokoll](../kgstv/README.md#steuerung-aus-kmdigi-und-anderen-oberflächen)

Unter **KG-STV** stehen außerdem **8APSK.6000bps** und **QPSK.4410bps** in den
Modulationslisten zur Auswahl. Bei Auswahl eines dieser Modi wechseln TX und RX
gemeinsam und verwenden intern libKMhsmodem. Bildauswahl, Textoverlay und
Senden/Stopp stehen auf derselben Arbeitsfläche zur Verfügung. Das Rufzeichenfeld
ist in diesen beiden Modi deaktiviert. KMdigi bereitet PNG-, JPEG- und BMP-Bilder
als JPEG bis 640 × 480 Pixel und 200.000 Bytes auf. Neue Sendebilder enthalten
JPEG-Restart-Marker und einen KMdigi-Index in einem APP15-Segment. Nach Empfang
des JPEG-Headers zeigt KMdigi vollständige Bildstreifen auch hinter einer Lücke.
Fehlende Streifen bleiben dunkel. Für JPEG-Dateien ohne diesen Index baut KMdigi
die Vorschau aus dem zusammenhängenden Dateianfang auf. Vollständig empfangene
Dateien öffnen sich als gewöhnliche JPEG-Bilder. KMdigi und HSmodem binden beim
Start je einen freien UDP-Port für Steuerbefehle, Antworten, Status, Bilder
und I/Q-Daten. Das Konstellationsdiagramm neben Spektrum und Wasserfall
zeigt die empfangenen Symbole und den Synchronisationsstatus für 8APSK
und QPSK. Die PCM-Ports sind 47120 und 47121.
[HSmodem-UDP-Protokoll](../hsmodem/README.md#udp-schnittstelle)

Im Modus **Wasserfalltext** gehen Text und Einstellungen an
`127.0.0.1:47130`. Antworten und Status kommen auf `127.0.0.1:47131` an.
[Wasserfalltext-UDP-Protokoll](../wftext/README.md#udp-schnittstelle-für-kmdigi)

Im Modus **QO100-PSK-Bake** startet KMdigi den Decoderthread direkt. Dieser
empfängt das Audio auf Port 47120 und sendet den geprüften Text über UDP an
`127.0.0.1:47134`. [PSK-Bakenprotokoll](../pskbake/README.md)

Im Modus **QO100 MM-Bake** konfiguriert KMdigi den Decoder über Port 47135.
Auf Port 47136 empfängt KMdigi Text, Bulletin-Teile und I/Q-Punkte für
die Konstellation. [MM-Bakenprotokoll](../mmbake/README.md#udp-protokoll)

Die sendenden Module senden Start-, Ende- und Abbruchmarkierungen direkt aus demselben Socket wie ihr PCM an den Wiedergabeport von `libKMaudio`. Die Endemarkierung folgt auf die letzten PCM-Pakete. Eine beim Moduswechsel neu konfigurierte Sitzungsnummer ordnet die Markierungen dem aktiven Modem zu. Das Format steht in `common/include/lwkit/ModuleEvent.hpp`.

Sat-Tracker und GUI binden je einen freien UDP-Port auf `127.0.0.1`. Die GUI sendet JSON-Datagramme mit `v: 1` und `type` `configure` oder `query`. Der Worker antwortet mit `catalog` und sendet regelmäßig `state` mit NORAD-ID, UTC-Zeit und Status. `source` bezeichnet den verwendeten Bahndatensatz und `feedErrors` meldet fehlgeschlagene Abrufe pro Quelle. Gültige Messwerte sind Azimut und Elevation in Grad, Entfernung in Kilometern und Radialgeschwindigkeit in Kilometern pro Sekunde. Eine positive Radialgeschwindigkeit bedeutet zunehmende Entfernung. `map` ergänzt für den ausgewählten Satelliten `latitude`, `longitude` und `altitudeKm`. Die Felder `past`, `future` und `footprint` enthalten Punktlisten in der Reihenfolge `[Breite, Länge]`. Damit die Ausleuchtzone an der Datumsgrenze zusammenhängend bleibt, kann ihre Länge über ±180° hinausgehen.

Für die Stundenansicht sendet die GUI `type: "upcoming"` mit einer positiven Anfrage-ID in `request`, den zu prüfenden NORAD-Nummern in `ids` und den Standortdaten in `observer`. Der Worker antwortet mit `type: "upcoming"`, derselben Anfrage-ID und den passenden NORAD-Nummern in `ids`.

## Linux

Die Qt-6-Werkzeuge sind auf Debian, Ubuntu und Linux Mint über `qt6-base-dev`, `qt6-l10n-tools` und `qt6-translations-l10n` verfügbar. Alternativ unterstützt das Projekt Qt 5.15 mit `qtbase5-dev`, `qttools5-dev-tools` und `qttranslations5-l10n`. Außerdem werden ein C++20-Compiler, CMake ab 3.20, Ninja und die
JPEG-Entwicklungsbibliothek (`libjpeg-dev`) benötigt. Für den RX-Systempegel beim Kompilieren von libKMaudio zusätzlich `pkg-config` und `libpulse-dev` installieren. Für den Bau von KMmmbake werden `zlib1g-dev` und `libxml2-dev` benötigt. Bei einem Bibliotheksbuild aus den Modulquellen wird auch Git benötigt.

```sh
./scripts/build.sh
./dist/linux/bin/KMdigi
```

Das Skript baut und testet die Anwendung. Es verwendet bevorzugt die CMake-Pakete in `../audio/dist/linux`, `../rtty/dist/linux`, `../sstv/dist/linux`, `../kgstv/dist/linux`, `../hsmodem/dist/linux`, `../wftext/dist/linux`, `../pskbake/dist/linux` und `../mmbake/dist/linux`. KMdigi benötigt KMaudio ab 1.9, KMrtty ab 1.2, KMsstv ab 1.3, KMkgstv ab 1.4, KMhsmodem ab 1.4, KMmmbake ab 1.1 sowie KMwaterfalltext und KMpskbake ab 1.0. Fehlende oder zu alte Pakete baut das Skript aus den Nachbarquellen in das eigene Buildverzeichnis. Über `KMAUDIO_PREFIX`, `KMRTTY_PREFIX`, `KMSSTV_PREFIX`, `KMKGSTV_PREFIX`, `KMHSMODEM_PREFIX`, `KMWATERFALLTEXT_PREFIX`, `KMPSKBAKE_PREFIX` und `KMMMBAKE_PREFIX` lassen sich stattdessen eigene Installationen auswählen. `KMDIGI_MODULE_SOURCE_DIR` verweist optional auf ein anderes Elternverzeichnis mit `audio`, `rtty`, `sstv`, `kgstv`, `hsmodem`, `wftext`, `pskbake` und `mmbake`. `KMDIGI_BUILD_DIR` und `KMDIGI_INSTALL_DIR` überschreiben die Ausgabeorte. Für einen Bibliotheksbuild aus den Quellen lädt CMake die Drittanbieterabhängigkeiten beim ersten Mal per Git oder als Quellarchiv.

`./scripts/build-appimage.sh` verpackt KMdigi und `rigctld` mit ihren Laufzeitbibliotheken. Installiere vor diesem Build `libhamlib-utils` unter Debian oder Ubuntu.

libft8 benötigt GNU Fortran, FFTW, Boost, curl und nlohmann-json. Unter Debian
oder Ubuntu kommen dafür die Pakete `gfortran`, `libfftw3-dev`,
`libboost-dev`, `libcurl4-openssl-dev`, `nlohmann-json3-dev` und
`pkg-config` hinzu. Das Buildskript baut libft8 aus einem benachbarten
Checkout oder aus dem Verzeichnis in `LIBFT8_SOURCE_DIR`.

```sh
LIBFT8_SOURCE_DIR=/pfad/zu/libft8 bash scripts/build.sh
```

Alternativ verweist `LIBFT8_PREFIX` auf die Installation von libft8 0.3.4
oder neuer mit Windows-Port. Bei direktem CMake-Aufruf heißt der
entsprechende Suchpfad `libft8_ROOT`.

## Windows x64 mit MSYS2 UCRT64

In der **UCRT64-Shell** die Werkzeuge des UCRT64-Kits installieren und aus dem KMdigi-Verzeichnis bauen.

```sh
pacman -S --needed git mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake \
    mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-qt6-base \
    mingw-w64-ucrt-x86_64-qt6-tools mingw-w64-ucrt-x86_64-qt6-translations \
    mingw-w64-ucrt-x86_64-libjpeg-turbo mingw-w64-ucrt-x86_64-zlib mingw-w64-ucrt-x86_64-libxml2 \
    mingw-w64-ucrt-x86_64-{gcc-fortran,fftw,boost,curl,nlohmann-json,pkgconf}
LIBFT8_SOURCE_DIR=/c/Quellen/libft8 bash scripts/build.sh
./dist/windows/bin/KMdigi.exe
```

Die Module verwenden beim Bau den gemeinsamen Protokollheader aus `../common/include`. Die Modul-DLLs einschließlich libft8 werden neben `KMdigi.exe` installiert. Qt, der Qt-Plattformtreiber und die Compilerlaufzeit kommen aus demselben MSYS2-UCRT64-Kit. Für den Start außerhalb der Shell muss dessen `ucrt64/bin` im Windows-`PATH` stehen oder die Laufzeitausstattung muss mit der Anwendung verteilt werden. Vorhandene Modulpakete unter `../audio/dist/windows`, `../rtty/dist/windows`, `../sstv/dist/windows`, `../kgstv/dist/windows`, `../hsmodem/dist/windows`, `../wftext/dist/windows`, `../pskbake/dist/windows` und `../mmbake/dist/windows` müssen mit derselben UCRT64-Toolchain gebaut sein.

## Tests

`ctest --test-dir build/linux --output-on-failure` prüft ohne Soundkarte die UDP-Steuerung von Audio, RTTY, SSTV und KG-STV, RTTY-Text und SSTV-Bildzeilen im direkten UDP-Rundlauf, HSmodem-Bilder in beiden Modulationen mit der KG-STV-Oberfläche und JPEG-Vorschau bei einem fehlenden Funkblock, den exklusiven Portwechsel, Statusereignisse, TX-Abbruchmarkierungen, Wasserfalltext mit Rasterdauer und Pegel, SSTV-Ladefehler, Vorschau, Empfangs-Endemeldung und den Wechsel der Qt-Arbeitsfläche. Für die MM-Bake prüft der Test zusätzlich die drei Textbereiche, das Zusammensetzen von Bulletin-Teilen und den Ablauf der Konstellationsanzeige bei ausbleibenden Daten. Die FFT und das Spektrumformat werden im KMaudio-Projekt separat getestet. Das Testprogramm kann zusätzlich reale oder virtuelle Audiogeräte prüfen. Dazu vor CTest die Gerätenamen aus dem Setup in `KMDIGI_TEST_CAPTURE` und `KMDIGI_TEST_PLAYBACK` setzen. Dieser Test startet die Audiogeräte und prüft Spektrum-Empfang per UDP, den Moduswechsel sowie die Wiederherstellung nach einer fehlgeschlagenen Gerätewahl.

## FT4/8

Wähle **FT4/8** in der Hauptleiste und **FT4** oder **FT8** oben auf der
Seite. Die Uhr und der Fortschrittsbalken zeigen den laufenden UTC-Slot.
Unter den Sendebedienelementen stehen der QSO-Zustand, das Ziel und die
geplante Nachricht mit Erstversuch oder Wiederholungsnummer. Während
KMdigi auf eine Antwort wartet, zeigt es den frühesten Slot und die
Nachricht, die bei ausbleibender Antwort wiederholt werden kann.
**Nur CQ** filtert die Empfangstabelle. Im unteren Protokoll stehen eigene
Aussendungen und empfangene Nachrichten mit dem eigenen Rufzeichen.

Für TX Rufzeichen und Locator eintragen und ein Wiedergabegerät auswählen.
**CQ rufen** startet im gewählten oder automatisch gefundenen Slot.
Ein Klick auf eine empfangene Station ruft sie an. Im Auto-Modus
kann libft8 auf CQ und Direktanrufe antworten oder selbst wiederholt CQ
rufen. **Abbrechen** stoppt die Wiedergabe und schaltet den Auto-Modus aus.
Mit **PTT über CAT** im Transceiver-Setup versendet KMdigi den PTT-EIN-Befehl
vor dem geplanten Audiostart. Der UTC-Slot läuft auch bei ausbleibender Quittung.
PTT AUS folgt nach der Wiedergabe einschließlich der Ausgabepufferzeit.
Für FT4/FT8 muss die Rechneruhr mit UTC synchronisiert sein.

**Frequenz** neben der UTC-Anzeige wählt die Dial-Frequenz für das ADIF-Logbuch und die CAT-Abstimmung.
KMdigi merkt sich die Auswahl getrennt für FT4 und FT8. Die Liste verwendet die
bevorzugten Standardwerte aus WSJT-X von 160 m bis 70 cm, soweit für die jeweilige
Betriebsart vorhanden. QO-100 trägt 2400,040 MHz Uplink und 10489,540 MHz Downlink
mit `PROP_MODE=SAT` und `SAT_NAME=QO-100` ein. Für CAT gilt bei QO-100 die im Transceiver-Setup hinterlegte Gerätefrequenz.
**TX-Audio (Hz)** ist die Tonfrequenz im Audiopassband. Abgeschlossene QSOs landen
in `ft4-8.adi` im KMdigi-Benutzerdatenordner. FT8 erscheint als `MODE=FT8`, FT4
im ADIF-Format als `MODE=MFSK` mit `SUBMODE=FT4`.
[WSJT-X-Frequenzliste](https://github.com/WSJTX/wsjtx/blob/master/models/FrequencyList.cpp) · [QO-100-Bandplan](https://amsat-dl.org/p4-a-nb-transponder-bandplan-und-betriebsrichtlinien/)

Unter **Setup → Einstellungen … → Logbuch** kannst du den QRZ.com-Logbook-API-Schlüssel hinterlegen. Das Auge im Eingabefeld blendet ihn für fünf Sekunden ein. KMdigi übernimmt ihn nach **OK**, sobald FT4/FT8 wieder im Leerlauf ist. Das Feld zu leeren und mit **OK** zu bestätigen entfernt den gespeicherten Schlüssel. Für den Upload eines abgeschlossenen QSOs braucht libft8 die gewählte Dial-Frequenz und ein QRZ-Abonnement mit API-Zugriff. Das FT4/FT8-Protokoll zeigt den lokalen ADIF-Eintrag, erfolgreiche QRZ-Uploads und eine Meldung, wenn QRZ den API-Schlüssel ausdrücklich als ungültig zurückweist.

## Weitere Module

Ein Modul ergänzt einen Eintrag in `src/modes.cpp`, einen `Modem`-Adapter, eine `ModePage` und ein Frequenzprofil. Das Modem erhält die Ports bei seiner Aktivierung. Das Modem tauscht PCM direkt mit libKMaudio über die konfigurierten UDP-Ports aus.

KMsstv, der darin enthaltene SSTV-Kern und KMwaterfalltext stehen unter GPL-3.0-or-later. Das Buildskript übernimmt die Lizenztexte aus den Modulpaketen, soweit diese dort vorliegen.
