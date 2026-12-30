# What's new

Newest first. Written for the player; the numbers after each point lead to the
list in BACKLOG.md.

## Night of 30 December 2026, "Smoother battles" (bff3653)

- **Big battles run better.** With 50 units fighting, the game now runs at
  almost full speed. With 100 it is still too slow, but less so. The processor
  has about a third less to do. (LB-06, LB-15)
- **The sound holds better in big battles.** The game keeps a larger reserve of
  sound, so one slow moment no longer tears a hole in it. With 100 units
  fighting there were 24 gaps in place of 77 in the same fight; a few are left.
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
