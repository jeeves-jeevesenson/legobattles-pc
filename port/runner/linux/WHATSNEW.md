# What's new

Newest first. Written for the player; the numbers after each point lead to the
list in BACKLOG.md.

## Evening of 30 December 2026, "Whole army"

- **Select more than nine units.** Draw a box round your whole army, or press
  one soldier twice to take all of its kind: up to 64 units come along and all
  of them follow the order. The panel then says how many you have, for example
  "26 Units Selected", and shows one portrait for each kind with its number,
  "x10", and one health bar for all of them. Press a portrait to take one of
  that kind out. With nine or fewer you see every unit, as before. Works in
  games against the computer, not online. Switch: Settings > Balance > Spells,
  "Select More Than Nine Units". (LB-28)
- **Groups walk smoothly.** Units that walk close together, behind a building or
  at the edge of the fog used to jerk along at 30 pictures a second while the
  map glided. Now they glide too, with their health bars. In a big fight about
  one unit step in five still jerks, mostly behind dust and hit stars. (LB-08)
- **Big battles run as fast as before, not faster.** Going from one part of the
  game's code to the next takes less work now, but the smooth groups use up what
  that saves. With three players and about 60 units it runs 27.9 steps a second
  in the big fight (28.0 before) and 23.0 when the armies appear (23.5 before);
  30 is full speed (one recorded battle, three runs each). (LB-15)
- **The menu names the right limit.** Settings > Display, "High refresh motion"
  goes up to 180 pictures a second. The text still said 150. (LB-09)

## 30 December 2026, "Steady hands"

- **The controls keep their size when you zoom out.** The buttons at the edge
  used to shrink with the map until they were hard to hit. When you zoom in
  close they still grow with it, to two and a half times that size at the
  closest zoom. Switch: Settings > Display, "Keep controls the same size". (LB-14)
- **Big battles run a bit faster.** The game no longer checks five things before
  each of its instructions, only one. With three players and about 60 units it
  ran 13 % too slow and now 6 % (one recorded battle, three runs each). Right
  after three full armies appear it is still clearly too slow. (LB-15)

## 30 December 2026, "Cinema" (6d72c23)

- **Cutscenes run at full speed.** They used to run 11 % too slow with broken
  sound, because the game's film player was the one part that had never been
  translated for the PC. Now it is. Picture and sound are the same as before,
  only on time. (LB-16)

## Morning of 30 December 2026, "The open way" (54d73b6)

- **Units take the open way at once.** They no longer walk to the end of a
  closed lane before they turn round. They look at the whole way ahead, not
  only at the next few steps. (LB-11)
- **Groups get places they can stand on.** Click beside trees, a wall or water
  and each unit gets a free place near the click, not one inside the trees.
  Where there is no room for all, some still end up further off, as before.
  (LB-12)
- **The computer's units do the same,** so some missions can be a little harder.
- **Not changed yet:** when somebody stands still in a narrow passage, the
  others wait or walk round him as in the original game. (LB-13)
- One setting brings the original movement back: Balance > Spells, "Units Find
  Their Way". It works in games against the computer, not online.

## Night of 30 December 2026, "Smoother battles" (7b00d57)

- **Big battles run better.** With 50 units fighting, the game now runs at
  almost full speed. With 100 it is still too slow, but less so. The processor
  has about a third less to do. (LB-06, LB-15)
- **The sound holds better in big battles.** The game keeps a larger reserve of
  sound, so one slow moment no longer tears a hole in it. In one recorded fight
  of 100 units it leaves 161 gaps in place of 215 (three runs each), so that is
  still far from good. An earlier note here said 24 in place of 77; that came
  from fights that were not the same.
  Sounds come about 35 thousandths of a second later than before. (LB-15)
- **The sound keeps going while the display changes,** for example with F11 or
  F10. (LB-03)
- **Scrolling uses all of a 165 Hz screen.** Before, every eleventh refresh or
  so showed the same picture twice. The game itself still runs at its original
  speed. (LB-09)
- **Health bars stay on their units** when they walk half behind something.
  (LB-21)
- **Fine wheels and touchpads zoom evenly.** (LB-22)
- **If leaving full screen fails,** the window comes back instead of staying
  broken. (LB-23)
- The log of a normal game now tells how many sound gaps and late pictures
  there were, so "it was choppy earlier" can be looked up. (LB-02)

## 30 December 2026, "Steadier cutscenes" (cf8cf19)

- Cutscenes have fewer gaps in the sound. They still run too slowly; the cause
  is known and in work. (LB-16)
- The second screen is only drawn when something on it changes. (LB-06)
