# Cave Flyer: Night Run

A side-scrolling cave game for an Arduino Uno, with a small neural network that learns to play by watching you. You fly the ship by raising and lowering your hand over a light sensor, and the cave scrolls in time with music.

The network trains on the Uno itself while you fly. It has 37 weights, takes up 148 bytes, and is saved to EEPROM after each run you fly, so it survives being unplugged.

I built it with the HERO board (Uno compatible) and parts from the 30 Days Lost in Space kit. I made it with Claude in one evening, after dinner. It was the end of December, so the built-in tune is Auld Lang Syne, for the new year.

The full story is on Medium: [I gave up Netflix for one night and taught an Arduino to fly](https://medium.com/@pliu27/i-gave-up-netflix-for-one-night-and-taught-an-arduino-to-fly-b52c9ae6154c).

## Before and after training

These are results from three runs of the Auld Lang Syne cave, which has 110 gates.

| Co-pilot, untrained | Me flying, co-pilot learning | Co-pilot, trained |
| --- | --- | --- |
| <img src="untrained.png" alt="Results screen: 68 of 110 gates" width="250"> | <img src="training.png" alt="Results screen: 91 of 110 gates" width="250"> | <img src="trained.png" alt="Results screen: 110 of 110 gates" width="250"> |
| 68 gates, best streak 15 | 91 gates, best streak 25 | 110 gates, best streak 110 |
| [Watch the untrained run](https://youtu.be/PiwG0t92ZZM) | [Watch the training run](https://youtu.be/zQOFenQh5ac) | [Watch the trained run](https://youtu.be/k4JVx-6uTFk) |

After a run you fly yourself, the results screen also shows how far the network's guesses were from your ship, as a recent average in pixels. In the middle photo it was 4.

## Modes

Turn the dial to choose a mode and press it to start. Pressing it during a run quits.

- **Phone song:** play a song on your phone and press the dial on its first beat. The cave scrolls at the song's tempo. If the gates drift off the beat, turn the dial to shift them.
- **Auld Lang Syne:** the buzzer plays the tune three times, faster each time, while the cave narrows. Fly near the middle and the notes come out right. Drift away and they go sour.
- **Co-pilot:** the network flies the Auld Lang Syne cave. Hands off.
- **Calibrate:** measure the room's light again.

The 4-digit display shows your current streak. The four beat LEDs step along with the music and double their speed once your streak reaches 10. The red LED lights when you hit a wall.

## Parts and wiring

| Part | Connections |
| --- | --- |
| 128x64 I2C OLED | VCC to 5V, GND to GND, SCL to A5, SDA to A4 |
| TM1637 4-digit display | VCC to 5V, GND to GND, CLK to 6, DIO to 5 |
| Rotary dial with push button | + to 5V, GND to GND, CLK to 2, DT to 3, SW to 4 |
| Buzzer | one leg to 10, the other to GND |
| Light sensor (photoresistor) | one leg to 5V, the other to A0 |
| 10k resistor | A0 to GND |
| 4 beat LEDs | long legs to 7, 8, 9 and 11; short legs joined, then one 220 ohm resistor to GND |
| Red crash LED | long leg to 12; short leg through its own 220 ohm resistor to GND |

The dial's CLK and DT have to stay on pins 2 and 3, the Uno's only external interrupt pins.

If you don't have a 10k resistor, leave it out, move the light sensor's 5V leg to GND, and set `HAVE_RESISTOR` to `false` in the sketch.

## Getting started

1. In the Arduino IDE, open Tools > Manage Libraries and install **U8g2** by oliver and **TM1637** by Avishay Orpaz.
2. Open `cave-flyer-nn.ino`, select Arduino Uno as the board, and upload.
3. Follow the light check on the screen. It takes one reading with your hand away and one with your hand an inch above the sensor. If it says there isn't enough shadow, put a lamp overhead.
4. Fly Auld Lang Syne a few times, then choose Co-pilot to see what it picked up.

To erase the network and start over, hold the dial in while plugging in the board.

If the picture is shifted or has a stripe of noise down one side, your OLED uses the SSD1306 chip instead of the SH1106. Swap the two `oled` lines near the top of the sketch.

## How the co-pilot works

The network has 4 inputs, 6 hidden units and 1 output. The inputs are the height of the middle of the cave at four points: half a beat behind the ship, at the ship, half a beat ahead and one beat ahead. The output is the height to fly at.

On every frame of a run you fly, the network makes its own guess, compares it with where your ship actually is, and does one step of backpropagation. Frames just after a crash are skipped so it doesn't learn from them. The hidden units use `x / (1 + |x|)` as their activation because it is cheap to compute.

The network never sees the ship's own height. If it did, it could score well in training by answering "stay where you are" and never learn to steer.

It copies whatever you do, so if you hug the ceiling, it will learn to do that too. Runs in Phone song mode train it as well.

## Settings to change

These are near the top of the sketch.

| Setting | What it does |
| --- | --- |
| `SONG_BPM` | Tempo of the song on your phone (130 by default) |
| `SONG` | Sections of the phone song's cave, each with a length in bars and an energy from 0 (wide and gentle) to 3 (tight zigzag) |
| `TUNE_BPM` | Tempo of each time around Auld Lang Syne |
| `NUDGE_MS` | How far one dial click shifts the phone song's cave |
| `SMOOTHING` | 1 for a twitchy ship, 4 for a sluggish one |

The learning rate is `LEARNING_RATE`, further down in the co-pilot section.
