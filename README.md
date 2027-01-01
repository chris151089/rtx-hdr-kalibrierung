# RTX Video HDR Kalibrierung

Ein Windows-Programm, das beim Einstellen von NVIDIA RTX Video HDR hilft. Es schickt Testbilder durch den HDR-Filter des Treibers, misst die Ausgabe in Nits und zeigt, welche Werte du in der NVIDIA App eintragen solltest.

![Abgleich: Ziel und echte RTX-Ausgabe nebeneinander](docs/abgleich.png)

Das Programm liest die NVIDIA-Einstellungen nur aus. Es ändert weder den Treiber noch die Registry.

## Ablauf

1. **Max. Helligkeit:** Regler schieben, bis die Raute im hellen Feld gerade verschwindet. Dort liegt die Grenze des Bildschirms.
2. **Mittlere Graustufen:** Grundhelligkeit an einer HDR-Szene einstellen (angenäherte Vorschau).
3. **Abgleich:** Werte in der NVIDIA App unter *System → Video → HDR* eintragen. Das Programm vergleicht Ziel und gemessene Ausgabe und schlägt Werte für Kontrast und Sättigung vor.

## Voraussetzungen

- NVIDIA-RTX-Grafikkarte mit RTX Video HDR, in der NVIDIA App eingeschaltet
- HDR-Bildschirm, HDR in Windows eingeschaltet
- Zum Bauen: Visual Studio mit C++-Werkzeugen und Windows SDK

Getestet bisher nur mit einer GeForce RTX 5070 unter Windows 10.

## Bauen

```
bauen.bat
```

Das erzeugt `RTX-HDR-Kalibrierung.exe`. Weitere Bibliotheken sind nicht nötig.

## Kommandozeile

| Aufruf | Wirkung |
|---|---|
| `RTX-HDR-Kalibrierung.exe --messen` | Gibt Regler und gemessene Kurve als Text aus |
| `RTX-HDR-Kalibrierung.exe --bild datei.png 3 1280 800` | Speichert eine Programmseite (0 bis 3) als PNG |

## Grenzen

- Gemessen wird das Signal der Grafikkarte, nicht das Licht des Bildschirms. Dafür ist ein Messgerät nötig.
- Der Zugriff auf den Filter und die Registry-Werte ist von NVIDIA nicht offiziell dokumentiert und kann sich mit einem Treiber-Update ändern.
- Der Treiber vergibt RTX Video HDR nur einmal im ganzen System. Läuft in einem Browser oder Player ein Video mit RTX HDR, wartet das Programm, bis der Filter frei ist, und misst dann automatisch.
- Der Treiber kann die Ausgabe begrenzen. Auf dem Testsystem kamen bei eingestellten 1500 Nits rund 1000 Nits heraus.

Dies ist kein Produkt von NVIDIA. NVIDIA und RTX sind Marken der NVIDIA Corporation.
