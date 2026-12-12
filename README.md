# Camper energy

A Tessera plugin that shows the power of a camper right now, from sensors you choose yourself, without Home
Assistant's Energy settings. The tile **Energy flow** draws what the camper uses as a circle in the middle and every
source around it: **solar** above, **shore power** left, the **alternator** (or a DC-DC charger, a generator) right
and the **battery** below, with its state of charge. A line joins each source to the middle. While power flows it
takes Home Assistant's energy colour and shows an arrow pointing the way it flows: into the camper, or out of it (the
battery charging, power going back to the shore). A quiet line is grey.

Two values of your own, such as the battery voltage or today's solar yield, sit in the upper corners. A small tile
shows the same as a list ("Battery charging 180 W · 78 %").

## How the values count

- **Solar** and the **alternator** always count as power into the camper.
- **Shore power**: positive is power into the camper. Turn on **Invert shore power** for a sensor the other way round.
- **Battery**: Victron and most battery monitors count charging as positive (the default). Home Assistant counts
  discharging as positive; choose that under **Battery sign** if your sensor does.
- **Consumption**: your own sensor, or, left empty, worked out from all sources together.
- Values in W, kW or MW are all understood.

## Set up

1. **Tessera:** add the plugin to a screen under Plugins, by the link to this GitHub repository. The screen builds once.
2. Under Layout, add the tile **Energy flow** from the Plugins group of the library.
3. In the inspector, choose your sensors for solar, shore power, the alternator, battery power, state of charge and
   (optionally) consumption. **Fill from a device** picks the sensors of a charge controller or battery monitor in one
   go. A source you leave empty is left out.
4. Optional: the name of the fourth source (alternator, DC-DC charger, generator), the view (automatic, flow, list),
   the threshold under which a line counts as quiet (5 W), and under **Values of your own** two more values.
5. Optional: a camper instead of a house in the middle. Add the icon `rv-truck` to the screen under Screen settings,
   Icons (screens with more than 4 MB of flash). The tile takes it by itself once the screen has it, else the house.

## About this plugin

I make this plugin in my free time, privately and without earning money with it, and share it free of charge as open
source under the [MIT licence](LICENSE). There is no warranty, no liability and no promised support.
