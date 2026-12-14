# Wohnmobil-Energie

Ein Tessera-Plugin, das die Leistung im Wohnmobil gerade jetzt zeigt, aus Sensoren, die du selbst wählst, ohne die
Energie-Einstellungen von Home Assistant. Die Kachel **Energiefluss** sieht aus wie die eingebaute Energie-Karte von Tessera: das
Wohnmobil als Kreis in der Mitte, **Solar** oben, **Landstrom** und **Lichtmaschine** (oder Ladebooster, Generator)
links, die **Batterie** unten und rechts zwei eigene **Verbraucher** (Kühlschrank, Heizung, Boiler …) mit dem
**Rest**, den keiner von ihnen misst. Jeder Kreis zeigt Icon und Wert; Batterie und Landstrom zeigen beide Richtungen
(lädt und entlädt, Bezug und Abgabe), die Batterie dazu ihren Ladestand. Linien mit abgerundeten Ecken verbinden sie.
Fließt Strom, nimmt eine Linie die Energiefarbe von Home Assistant an und zeigt einen Pfeil in Flussrichtung; eine
ruhige Linie ist grau.

Zwei eigene Werte, etwa die Batteriespannung oder der Solarertrag heute, stehen in den oberen Ecken. Eine kleine
Kachel zeigt dasselbe als Liste („Batterie lädt 180 W · 78 %“).

## Wie die Werte gezählt werden

- **Solar** und die **Lichtmaschine** zählen immer als Strom ins Wohnmobil.
- **Landstrom**: positiv heißt Strom ins Wohnmobil. Zählt dein Sensor andersherum, schalte **Landstrom umkehren** ein.
- **Batterie**: Victron und die meisten Batteriewächter zählen Laden positiv (Standard). Home Assistant zählt
  Entladen positiv; wähle das unter **Vorzeichen der Batterie**, wenn dein Sensor es so macht.
- **Verbrauch**: dein eigener Sensor, oder leer gelassen aus allen Quellen zusammen ausgerechnet.
- Werte in W, kW oder MW werden alle verstanden.
- **Batterie ohne Leistungssensor**: Wähle Batteriespannung und Batteriestrom. Der Kreis zeigt beide, die Leistung ist
  Spannung × Strom und wird gezählt wie der Strom (**Vorzeichen der Batterie**).
- **Ladebooster ohne Leistungssensor** (Victron Orion XS): Wähle Eingangs- und Ausgangsspannung. Der Kreis zeigt
  beide; die Linie zeigt Laden, solange die Eingangsspannung bei 13,3 V oder mehr liegt (der Motor läuft).
- **Powerstation**: Wähle den Schalter ihres AC-Ausgangs (EcoFlow „AC ports“): Bei EIN zeigt der linke Kreis die
  Powerstation, die Leistung misst weiter der Landstrom-Sensor (AC-Eingang des Wohnmobils). Ein Tippen auf den
  Kreis schaltet sie. Oder wähle ihre
  AC-Ausgangsleistung. Sie tritt an die Stelle des Landstroms: Liefert sie mehr als
  5 W, zeigt der linke Kreis die Powerstation (mit eigenem Symbol und eigener Farbe), sonst den Landstrom. Unter 5 W
  gilt eine Linie als ruhig.
- **Schalter Ladegerät**: Wähle den Schalter des Ladegeräts und den Kreis, zu dem er gehört. Ein Tippen auf diesen
  Kreis schaltet es; grün heißt EIN.

## Einrichten

1. **Tessera:** Füge das Plugin einem Bildschirm hinzu, unter Plugins über den Link zu diesem GitHub-Repository. Der
   Bildschirm wird einmal neu gebaut.
2. Lege unter Layout die Kachel **Energiefluss** aus der Gruppe Plugins der Bibliothek an.
3. Wähle im Inspektor deine Sensoren für Solar, Landstrom, Lichtmaschine, Batterie-Leistung, Ladestand und (wahlweise)
   Verbrauch. **Von einem Gerät füllen** übernimmt die Sensoren eines Ladereglers oder Batteriewächters in einem
   Schritt. Eine Quelle, die du leer lässt, fällt weg.
4. Wahlweise: die Bezeichnung der vierten Quelle (Lichtmaschine, Ladebooster, Generator), die Darstellung
   (automatisch, Energiefluss, Liste), eine **Powerstation** anstelle des Landstroms, unter **Verbraucher**
   zwei Verbraucher mit ihrem Symbol (und ob der Rest erscheint) und unter **Eigene Werte** zwei weitere Werte.
5. Wahlweise: ein Wohnmobil statt des Hauses in der Mitte. Nimm dazu das Icon `rv-truck` unter Bildschirm-
   Einstellungen › Icons auf (Displays mit mehr als 4 MB Flash). Die Kachel nimmt es von selbst, sobald der Bildschirm
   es hat, sonst das Haus.

## Über dieses Plugin

Ich mache dieses Plugin in meiner Freizeit, privat und ohne Geld damit zu verdienen, und teile es kostenlos als Open
Source unter der [MIT-Lizenz](LICENSE). Es gibt keine Gewährleistung, keine Haftung und keinen zugesagten Support.
