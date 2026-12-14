# Changelog

## 0.6.0
- A tap on the circle on the left switches the power station when it is chosen as a switch; its name says ON while
  it is on. Together with the charger's switch the tile has two switches.

## 0.5.0
- The power station can be a switch too (its AC output, EcoFlow's "AC ports"): while it is on, the circle on the left
  is the power station, and the shore's sensor (the camper's AC input) gives the power that comes in.

## 0.4.0
- A power station in the shore's place: its own sensor (its AC output). While it delivers more than 5 W the circle on
  the left shows it, with its own icon (home-battery) and colour, else shore power; both count into the camper.
- The threshold is a fixed 5 W now, to make room for the power station (a tile has 24 options at most).

## 0.3.0
- A battery known by its voltage and current: its circle shows both ("13,38 V", "+15,2 A") and the tile works out its
  power (V × A) when no battery power is chosen.
- A DC-DC charger known by its voltages (a Victron Orion XS): its circle shows the input (the starter battery) and the
  output voltage, and its line shows charging while the input says the engine runs (13.3 V and more).
- A tap on the charger's circle (shore power, consumer 1 or 2) switches the charger chosen as a switch; the circle is
  green while it is on and grey while it is off, its name says ON or OFF. In the list, a tap on its row does it.
- Two consumers instead of four, to make room for these options (a tile has 24 at most).

## 0.2.0
- Drawn the way Tessera's own energy card draws a house: every circle holds its icon and value, its name stands over
  or under it; solar above, shore power and the alternator left, the battery below, the camper in the middle.
- Up to four consumers of one's own (fridge, heating, boiler, socket, light, TV, fan) right of the camper, each with
  its own icon and the entity's name, and the rest that none of them measures (can be turned off).
- Lines with rounded corners: solar comes down and the battery up into the camper, the consumers branch off to the
  right; the arrow sits on the longest straight part.
- The battery and the shore show both ways in their circle: charging and discharging, what comes in and what goes
  back, with arrows, and the battery's charge beside its icon. A small circle shows the one value that flows.

## 0.1.0
- First version: the tile Energy flow. What the camper uses in the middle; solar, shore power, the alternator (or a
  DC-DC charger, a generator) and the battery around it, each joined to the middle by a line that takes its energy
  colour and an arrow the way the power flows. The battery shows its state of charge, the consumption is a sensor of
  its own or worked out from the sources. Two values of one's own in the upper corners; a small tile shows a list.
- The middle shows a camper (`rv-truck`) when the screen carries that icon (Screen settings, Icons), else a house.
