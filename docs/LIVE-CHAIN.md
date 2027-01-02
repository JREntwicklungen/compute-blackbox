# Live Chain und leere Effektbibliothek nach einem Update

Nur für eine wieder gestartete COMPUTE-Box nach abgeschlossenem oder abgebrochenem Update.
**Bei laufender Installation, Migration oder Wiederherstellung hier stoppen.** Ein offener
Update-Auftrag kann gültig sein. Bei „Live Chain“ allein zuerst prüfen, ob sich ein
gespeichertes Preset auswählen lässt.

## Was auf der Black Box passiert ist

Zweimal zeigte dieselbe Legacy-Box „Live Chain“ und eine leere Bibliothek.
Beim ersten Vorfall meldete der Installer zusätzlich „effect storage I/O error“.
In beiden vollständigen Speicherabbildern waren die sieben Presets und 61 Dateien lesbar.
Beide Male half das Entfernen der zurückgebliebenen Update-Markierung mit einem
auf die jeweilige Sicherung begrenzten Werkzeug. Der Nutzer bestätigte die Rückkehr
zum normalen Betrieb. Die Ursache dafür, dass die Markierung stehen blieb, ist offen.

Diese beiden Legacy-Anwendungen sind freigegeben für die Prüfung:

- COMPUTE 0.9.7, Diagnose-Build da17ff1d7829
- COMPUTE 0.9.9-alpha.usb.2, exakt der geprüfte Build

Der Versionsname allein genügt nicht. Das Werkzeug verlangt den bekannten
Anwendungsinhalt, das geprüfte Bootlayout, JEDEC 0xeb6014 (1 MiB) und den exakten
Inhalt des gesamten temporären Update-Bereichs. Andere Versionen, Modern und
abweichende Transaktionen werden abgelehnt. Keine Prüfsumme manuell anpassen.

## macOS

1. Diesen Branch lokal auschecken. Python 3, Node.js 22, libusb und einen
   Web-MIDI-fähigen Browser verwenden. Den RAM-Loader wie in [Recovery](RECOVERY.md)
   beschrieben aus der in [recovery_usb.py](../tools/recovery_usb.py) festgelegten
   [Quelle beziehen](https://raw.githubusercontent.com/kagaimiq/jl-uboot-tool/c32b28e7a04f873f526ba929cb1bae9f05442fe9/data/loaderblobs/usb/wl82loader.bin). Unter `build/preset-rescue/wl82loader.bin` ablegen.
   Die Datei wird vor dem Start auf Größe und SHA-256 geprüft.
2. Nur eine Box direkt anschließen. Stromversorgung sichern, Wiedergabe und Monitoring
   stoppen. Im Projektordner `python3 -m http.server 18769 --bind 127.0.0.1 --directory web`
   starten. [Lokalen Installer öffnen](http://127.0.0.1:18769/?recovery=advanced),
   Connect, Advanced und Advanced Recovery wählen. Kein Install, Reset oder Restore.
3. [Blackbox-Reparatur.command](../Blackbox-Reparatur.command) im Finder doppelklicken
   oder im Projektordner `zsh Blackbox-Reparatur.command` starten. Mac-Passwort nur
   im Terminal eingeben. Erst bei „waiting for the pedal“ **Enter USB ROM recovery**
   wählen und bestätigen. Die Box pausiert Audio. USB angeschlossen lassen.
4. Das Programm liest zweimal und legt unter `~/Documents/BlackBox-Sicherung/LiveChain-…`
   eine neue private Sicherung ab. Das Abbild enthält Geräte- und Kopplungsdaten.
   Nicht hochladen. Der lokale LIB6-Leser prüft die Bibliothek. Anzahl der Presets
   kontrollieren. Enter beendet den Vorgang ohne Flash-Änderung.
   Bei „Complete capture only“ ist die Rohkopie gesichert. Eine vollständige
   Wiederherstellung ist damit nicht freigegeben. Bei offenem Update fordert die
   Sicherung keinen Neustart an. Auf die Rückkehr als COMPUTE warten. Bleibt die
   Box im ROM-Modus, hier abbrechen und das Protokoll aufbewahren.
5. Nur wenn die angezeigten Daten stimmen und COMPUTE wieder gestartet ist,
   `JA` und danach `ERASE E4000` eingeben. Nach „waiting for the pedal“ erneut
   Connect bzw. Reconnect und **Enter USB ROM recovery** wählen.
6. Bis zum Neustart USB und Strom angeschlossen lassen. Nach „Verified twice“
   im Editor neu verbinden und die Bank, Presets und NAM am Pedal kontrollieren.
   Bei Fehler oder fehlendem Neustart das Protokoll und die Sicherung aufbewahren.
   Keine blinde Wiederholung, keine Neuinstallation. Ein Stromausfall kann einen
   erneuten ROM-Zugang erforderlich machen.

## Technische Grenzen

[ota_boot_cleanup](../firmware/hardware/bsp/ota.c) schützt einen gültigen Auftrag
bei 0xE4F00. [update.h](../firmware/usb/update.h) deaktiviert dann den Speicherzugriff.
Die Reparatur gleicht zwei weitere vollständige Lesungen mit der gesicherten Kopie ab.
Nur Sektor 0xE4000–0xE4FFF wird einmal gelöscht. Vor der Markierung müssen alle Bytes
dieses Sektors leer sein. Zwei erneute vollständige Lesungen müssen exakt dem Sollbild
entsprechen. Erst danach wird der Neustart angefordert. Die Firmware kann beim Booten
die übrigen temporären Update-Sektoren selbst bereinigen. Es wird keine Firmware
installiert und keine alte Bank zurückgespielt.

Offline ohne USB lässt sich ein Archiv mit
`python3 -I tools/live_chain.py /Pfad/zur/Sicherung.compute-device` auf das
Fehlerbild prüfen. Für Schreibzugriffe ausschließlich den macOS-Starter verwenden. Nur dieser prüft
zusätzlich die LIB6-Bibliothek. Die interne Schreiboption des Python-Werkzeugs
führt diese Prüfung allein nicht aus.
Die automatisierten Tests verwenden synthetische Daten. Der neue kombinierte
Starter wurde noch nicht an einer erneut betroffenen Box durchgespielt.
