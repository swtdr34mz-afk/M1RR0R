# HANDOFF

**Stand (1.1.2027):** 0.1 ist als Testversion gebaut. Geprüft mit simuliertem Handy im echten OBS-Kern (Linux 30.0, Windows 33.1 in Wine), Installer in Wine. Am Ziel-PC läuft es (OBS 33.1, Pixel 8 am USB-Kabel, 1080 x 2400): Quelle hinzugefügt, Bild nach rund 5 s da.

**Offen am Ziel-PC:** Handy drehen, Kabel ziehen und anstecken, ob Zuweisungen am MIDI-Controller in der DAW erhalten bleiben. Beim ersten Start bleibt die Quelle ein paar Sekunden leer, bis adb läuft: dort schon die Karte „Verbinde“ zeigen.

**Nächster Schritt:** Passt alles: `VERSION` auf 1.0, Abschnitt `## 1.0` in `CHANGES.md`, nach `main`. Der Release kommt dann von selbst (0.x wird nie veröffentlicht). Danach Homepage-Karte und Discord.

**Wissen**
- Spricht direkt mit dem adb-Dienst (Port 5037), kein adb-Aufruf je Befehl. Läuft schon einer (auch andere Version), wird er benutzt und nie neu gestartet.
- Die Server-Datei am Handy heißt pro Verbindung anders und löscht sich selbst. Beim Trennen beendet `pkill` den Server, dessen Aufräumer stellt „wach halten“ und Tipp-Punkte zurück.
- Neue scrcpy-Version: `SCRCPY_VERSION` in `src/plugin.cpp`, `SCRCPY` in `build.sh`, Prüfsumme in `packaging/scrcpy.sha256`; Protokoll in `Streamer.java` vergleichen.
- FFmpeg ist nur als H.264-Decoder fest eingebaut, damit OBS-Updates nichts kaputt machen.
- Hinweis-Karten: `python3 tests/make_cards.py`.

**Entscheidungen**
- Öffentlich. Ton standardmäßig aus. Versionen zweiteilig.
