# Blackbox – USB-Audio eingrenzen

## Stand und Grenzen

Nur für die Diagnose auf `feature/usb-hardware-debug`. Kein freigegebener
Installer. Der experimentelle Build darf nicht mit der normalen Version 0.9.7
verwechselt werden. Für den ersten Vergleich genügt die bereits installierte
DI/WET-Version. Keinen neuen Build allein für diesen Vergleich flashen.
Die USB-Diagnoseseite benötigt Firmware ab `693ca1a3` und den passenden
Editor. Der alte DI/WET-Stand liefert diesen Bericht noch nicht.

## Erster Vergleich ohne Firmwarewechsel

1. Monitorlautstärke reduzieren, beide Analogausgänge separat abhören.
   Softwaremonitoring, Reamp, USB-Return und alle USBMASCHINE-Blöcke
   ausschalten. Preset und Scene notieren, nichts überschreiben.
2. Ohne USB einschalten und 15 Sekunden spielen. Dann USB anschließen,
   zunächst alle Audio-Apps geschlossen lassen. Weitere 15 Sekunden spielen.
   Notieren, ob links und rechts erhalten bleiben und wann das erste Stottern
   auftritt. Auch das Betriebssystem kann selbst Streams öffnen.
3. Bei 48 kHz nur aufnehmen, dann alle Streams stoppen. Nur abspielen,
   stoppen, zuletzt gleichzeitig aufnehmen und abspielen. Für Playback
   eine leise, bekannte Quelle verwenden. Das Eingangssignal der DAW
   nicht auf den Pedal-Return routen. Nach jeder Phase USB abziehen und
   beobachten, ob die Gitarre ohne Neustart wieder normal klingt.
4. Bei Ausfall abbrechen und die erste fehlerhafte Phase festhalten.
   Falls möglich, die Störung mit einem externen Aufnahmegerät festhalten.
   Bleibt die Box stumm, USB trennen und neu starten.

## Messung mit Diagnosefirmware nach technischer Freigabe

Mit dem passenden Branch im Projektordner den Editor lokal bereitstellen.

```sh
python3 -m http.server 8760 --bind 127.0.0.1 --directory web
```

In Chrome oder Edge [den lokalen Editor](http://127.0.0.1:8760/editor.html)
öffnen, per USB-MIDI verbinden und SysEx erlauben. Im Gerätebereich
**Report → USB Audio Diagnostics → Copy Diagnostics** wählen. Das liest
einen neuen Schnappschuss. Bei alten Builds nur die vorhandenen DMA- und
CPU1-Berichte verwenden. Keine NOR-Dumps versenden.

* Bei unveränderten Einstellungen jeweils vor und nach 15 Sekunden kopieren.
  Beim ersten Fehler zusätzlich DMA Diagnostics und CPU1 Diagnostics sichern.
  Eine Aufnahme auch ohne geöffneten Editor wiederholen, um MIDI-Verkehr als
  Einfluss zu erkennen.
* Zuerst ohne NAM, danach NAM allein, dann NAM mit CAB Short prüfen.
  Mit DMA16 beginnen. Erst nach sauberem Durchlauf DMA8 und DMA32 sowie
  44,1 kHz prüfen. Keine verweigerten Kombinationen erzwingen.
* Während Duplex die vier Scenes A–D wechseln, einen gespeicherten
  Vergleichssound laden, den Tuner öffnen und wieder schließen. Danach
  Wiedergabe beenden, Aufnahme beenden, abziehen und wieder verbinden.
  Keine Presets speichern. Den ersten abweichenden Schritt isoliert wiederholen.
* Flex erst danach bei geschlossenen Streams unter Global Settings aktivieren.
  Mit CH1 DI, CH2 Output und Return Off beginnen. Gleiche Quellen müssen
  L/R liefern, verschiedene jeweils L. Mit geschlossenem Gate muss DI
  bestehen bleiben und Post Gate verstummen.
* Für einen Loop bewusst Send wählen. Bei gültigen Nullsamples ist Stille
  korrekt. Beim Stoppen der Wiedergabe muss die Gitarre zurückkehren.
  Pre und Post getrennt prüfen. Einen aktiven USBMASCHINE-Block seriell und
  parallel testen. Für jeden Wechsel Lautstärke klein halten und keine
  Verbindung von Output zurück zum Return herstellen.

## Protokoll

Pro Fall Modell/Profil, Firmware-Build, Host und Betriebssystem, DAW,
Samplerate, Hostpuffer, DMA, Preset, Scene, Effekte, Capture/Playback,
analoge Kanäle L/R, Dauer und Ergebnis nach Abziehen angeben. Für die
Latenzmessung den gleichen Anschlag über einen Splitter direkt und vom
Analogausgang auf zwei Spuren desselben externen Interfaces aufnehmen.
Zeitversatz in Samples durch die Abtastrate teilen. Den DAW-Monitor
separat messen.

Alt 0 bedeutet geschlossener Endpunkt, Alt 1 eine vom Host angeforderte
Richtung. Enabled und Playing unterscheiden Annahme und laufenden Transport.
Amp 0/1/2 bedeutet aus, Aufwärmen, bereit. Input und Ready sind Frames,
Epoch zählt Neuinitialisierungen einschließlich regulärer Wechsel. ASRC CPU1
zählt Einreichungen, keine garantierten Abschlüsse. CPU0 zählt direkte und
beim Einreichen zurückgefallene Batches. Die seltene Nachberechnung eines
abgebrochenen CPU1-Jobs wird nicht separat gezählt. Der Bericht ist ohne
IRQ-Sperre gelesen. Bei einem Wechsel wiederholen. Die Clock ist die letzte
Beobachtung, kein Frequenzzähler. Ein Gap von null kann auch eine fehlende
Messung anzeigen. Neue DMA-Fehler, NAM-Misses, XRUNs, Kanalverlust, hörbare
Klicks oder abweichender NAM-Klang verhindern die Abnahme.

## Diagnosebuild 4bb13d1a8626

[Quick Build](https://github.com/JREntwicklungen/compute-blackbox/actions/runs/52863960056)
und [Qualifikation](https://github.com/JREntwicklungen/compute-blackbox/actions/runs/52863960121)
gehören zusammen. Die Paketprüfung war erfolgreich. Der PCM-Vergleich,
das Flash-Limit und die IRQ-Qualifikation sind fehlgeschlagen.
**Diesen Build noch nicht flashen.** Der Vergleich auf der bereits
installierten Firmware bleibt möglich.

Für das gemeldete extreme NAM-Stottern die Audio-App schon vor dem
Verbinden öffnen. Bei gestopptem Transport die Blackbox als Gerät wählen.
Festhalten, ob das Stottern sofort, beim Scharfschalten oder beim Start
einsetzt. Die App kann auch im Stopp beide USB-Richtungen offen halten.
Am analogen Ausgang direkt hören. Einmal den Encoder um eine Rastung
drehen und die Reaktion des Displays mit dem Ton vergleichen. Bei
Störungen sofort abbrechen. Festhalten, ob das Freigeben des Audiogeräts
in der App bei weiterhin eingestecktem Kabel Ton und Bedienung wiederherstellt.

**USB isolated** bedeutet, dass die Firmware die USB-Audiobearbeitung nach
einer Serie von DMA-Problemen abgeschaltet hat. Die App kann weiterhin
offene Streams sehen. Capture liefert Nullen und Playback wird verworfen.
Zuerst den Bericht kopieren, dann beide Richtungen vollständig schließen
und die App erneut öffnen. Die Schutzfunktion gilt für den lokalen
Gitarrenbetrieb. Reamp benötigt das USB-Signal und ist ausgenommen.

Die erste Rückmeldung grenzt den Fehler bereits auf eine geöffnete
Audio-App ein. Für den nächsten Vergleich sind die beiden Einzelfälle
„nur Aufnahme“ und „nur Wiedergabe“ am aussagekräftigsten. Falls die
App immer beide Richtungen öffnet, diesen Fall als Duplex kennzeichnen.
