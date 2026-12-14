# Camper energy

A Tessera plugin that shows the power of a camper right now, from sensors you choose yourself, without Home
Assistant's Energy settings. The tile **Energy flow** looks like Tessera's own energy card: the camper as a circle in the
middle, **solar** above, **shore power** and the **alternator** (or a DC-DC charger, a generator) left, the **battery**
below, and two **consumers** of your own right of it (fridge, heating, boiler …), with the **rest** that none
of them measures. Every circle holds its icon and value; the battery and the shore show both ways (charging and
discharging, in and out) and the battery its state of charge. Lines with rounded corners join them. While power flows a
line takes Home Assistant's energy colour and shows an arrow pointing the way it flows; a quiet line is grey.

Two values of your own, such as the battery voltage or today's solar yield, sit in the upper corners. A small tile
shows the same as a list ("Battery charging 180 W · 78 %").

## How the values count

- **Solar** and the **alternator** always count as power into the camper.
- **Shore power**: positive is power into the camper. Turn on **Invert shore power** for a sensor the other way round.
- **Battery**: Victron and most battery monitors count charging as positive (the default). Home Assistant counts
  discharging as positive; choose that under **Battery sign** if your sensor does.
- **Consumption**: your own sensor, or, left empty, worked out from all sources together.
- Values in W, kW or MW are all understood.
- A **battery without a power sensor**: choose its voltage and current. The circle shows both, and the power is
  voltage × current, counted the way the current counts (**Battery sign**).
- A **DC-DC charger without a power sensor** (Victron Orion XS): choose its input and output voltage. The circle shows
  both; the line shows charging while the input voltage is 13.3 V or more (the engine runs).
- **Power station**: choose its AC output switch (EcoFlow's "AC ports"): while it is on, the left circle shows the
  power station and the shore sensor (the camper's AC input) gives its power. A tap on that circle switches it. Or choose its AC output power. It takes the shore's place: while it delivers more than 5 W the
  left circle shows the power station (its own icon and colour), else shore power. Below 5 W a line counts as quiet.
- **Charger switch**: choose the charger's switch and the circle it belongs to. A tap on that circle switches it;
  the circle is green while it is on.

## Set up

1. **Tessera:** add the plugin to a screen under Plugins, by the link to this GitHub repository. The screen builds once.
2. Under Layout, add the tile **Energy flow** from the Plugins group of the library.
3. In the inspector, choose your sensors for solar, shore power, the alternator, battery power, state of charge and
   (optionally) consumption. **Fill from a device** picks the sensors of a charge controller or battery monitor in one
   go. A source you leave empty is left out.
4. Optional: the name of the fourth source (alternator, DC-DC charger, generator), the view (automatic, flow, list),
   a **power station** in the shore's place, under **Consumers** two consumers with their icon
   (and whether the rest shows), and under **Values of your own** two more values.
5. Optional: a camper instead of a house in the middle. Add the icon `rv-truck` to the screen under Screen settings,
   Icons (screens with more than 4 MB of flash). The tile takes it by itself once the screen has it, else the house.

## About this plugin

I make this plugin in my free time, privately and without earning money with it, and share it free of charge as open
source under the [MIT licence](LICENSE). There is no warranty, no liability and no promised support.
