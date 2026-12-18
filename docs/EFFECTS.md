# Effects: particle emitters

How the original makes and draws its particle effects, from the executable
(behaviour described in our own words; addresses are Dredd.exe's). Where we
had to choose something that is not in the export, it is marked *inferred*.

## Particle emitters (ENTI type 0xA)

The factory (0x435C70, case 10) builds the entity 0x454670 (0xB0 bytes). In
single player it also builds a proxy, 0x453900 (0xF4 bytes), with the same id
and the same record. The proxy owns the particle system. The entity's own
methods are not in the export; the proxy's are:

* 0x453890 turns it on or off;
* 0x453760 builds the system;
* 0x453D40 runs each frame.

At the end of its constructor the entity posts itself message 3 (the record's
"starts on" byte is set) or 4. So messages 3 and 4 turn an emitter on and off,
and the level script's SMSG lists send them the same way.

The record's layout is in `src/formats/asura/Particles.hpp`. Version 4 has
0x40 words after the version, and the chunk is 268 bytes. Version 3 has one
word less. The layout was checked against the round 40 report's dumps:

* ar_01: falling sparks, gravity 10.
* ar_03: an emitter that starts off, 40 a second.
* ar_05: smoke rising on negative gravity.
* ar_06: smoke.

### Building the system (0x453760 -> 0x422300 -> 0x421660)

The proxy hands the system these values:

* the position and direction;
* a template, either inline (0x48 bytes, from the record) or named (a
  16-character name looked up in the table the PCLT chunk loads, 0x4398C0 and
  0x420C30);
* a parameter block (0x4215F0) holding:
  * speed, rate, the time to emit and spread;
  * the "endless" byte;
  * the wind (bytes on, gusts, turbulence; direction, speed and highest speed);
  * "by chance", the chance and gravity.

The system is refused (dead at once) unless the rate and the time to emit are
both above 0. The interval is 1 / rate.

The particle array holds a whole number plus one. That number comes from a
float the export does not show. We use rate / template life rate, the number
alive at once (inferred).

The proxy's start age (record word 63) is taken off the time to emit once.

A template that is not named never collides: 0x454670 clears flag 0x40.

### Each frame (0x421890)

* **Timing.** The time since the last spawn grows by dt. Unless the emitter is
  endless, the time to emit falls by dt; below 0 it stops emitting.
* **Spawning.** While the time since the last spawn exceeds the interval, a
  particle is born, provided the system is still emitting and is not full.
  With "by chance" set, it is born only when a random number is below the
  chance.
  * It starts at the emitter, with velocity = direction x speed.
  * It gets (r - 0.5) x spread added to x and z, and subtracted from y.
  * Its life is 1, and its size and colour are the template's starting ones.
  * It is then moved on by the time since it was due, with half of gravity
    times that time squared when flag 2 is set.
  * The time since the last spawn drops by one interval, or is emptied when
    the array is full.
* **Moving and ageing.** For each particle:
  * Flag 2 adds gravity x dt to the y velocity (data space: + is down).
  * Wind (when on) adds dt x direction x (wind speed - velocity along the
    direction), when that difference is above 0.
  * Position += velocity x dt.
  * Flag 0x80 (drag) takes velocity x dt off the velocity.
  * Flag 8 sets the colour (0x4223B0). In the first tenth of its life (life
    above 0.9) it fades in, as start colour x 9 x (1 - life). After that it is
    end + (start - end) x life. Both are capped at 1.
  * Flag 0x10 sets the size to end + (start - end) x life.
  * Life falls by the template's rate x dt. The particle goes at 0.
* **Wind.** Turbulence moves the wind's x and z by (r - 0.5) x 0.05, then
  normalises it. Gusts move its speed by the same amount, and reset it to the
  lowest when it leaves the range.
* **Random numbers** are (rand & 0x7F000000) / 2^31: 0 to 1 in 128 steps.
* **Hidden systems.** An endless system that no camera sees is not updated;
  we update every system.

### When it ends (0x453D40)

A system that has stopped emitting and has no particles left is gone. If the
emitter is still on, the proxy builds a new one when the record is endless,
and otherwise turns the emitter off.

Message 4 stops emitting and lets the particles die (0x421100). Message 3
builds a new system unless one is still emitting.

With word 42 not 999 the emitter follows that object, at the offset and
rotation in words 43..54. We do not do this yet.

### Drawing (0x476AE0)

Each particle is a quad facing the camera:

* Its corners are the centre plus and minus the size along the camera's right
  and up axes, so the size is half the side.
* With flag 0x100 the quad is turned by a random angle every frame. The
  angle's scale is the constant at 0x5E854C, which we take to be a full turn
  (inferred).
* With flag 0x20 the quad is stretched from the previous position to the
  current one. We draw it unstretched for now.
* The texture is `specialfx\partclfx.tga` (0x476A30). The corners take the
  template's rectangle: (u0, v0), (u1, v0), (u1, v1), (u0, v1).
* The colour is the particle's, as RGBA.
* It is drawn as a triangle fan, in the template's blend mode (0x478940). Mode
  5 is source alpha, one: added to what is behind, scaled by alpha. We draw
  mode 5 only; the report lists the modes the data uses.

### Blend modes (0x478940)

| Mode | Source | Destination |
|---|---|---|
| 1 | source alpha | 1 - source alpha |
| 2 | zero | 1 - source colour |
| 3 | destination colour | zero |
| 4 | destination colour | source colour |
| 5 | source alpha | one |
| 6 | 1 - destination colour | zero |
| 7 | zero | one |
| 9 | destination colour | one |
