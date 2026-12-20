# Memory triggers: the game's own state as an input

**Status (2026-12-20):** planned, nothing built. Two visions merged into one plan:

- **Erik's notes (2026-12-20):** a place in memory, down to a single bit, with a value and a
  name, becomes an *input* of the strength maps (UX-19 to UX-23). Not held works on it too.
- **Horizons idea 2, *Triggers from the game itself*** (Claude's walk through the app,
  logged at Mikael's request, 2026-12-11): a new *When* for rules: this byte changed, went
  up, went down. Corruption then follows play ("every time you take damage").

They meet in the middle: both need a named condition on the game's memory, kept for the game
and checked every frame. Mikael's **Find a value** (#89) is how you find the place: today
its **Name It** keeps a named area, and a trigger is one step further.

## The example that started it

Super Mario World: a self-corrupting setup where the picture gets more corrupted for every
frame Mario is in the air and slowly comes back while he's on the ground.

- [SMW Central's memory map](https://www.smwcentral.net/?p=memorymap&game=smw&region=ram&address=7E0072&context=)
  lists `$7E0072` as Mario's jump state; Erik read one of its bits as the "in the air" flag.
  To check in the Memory page (or with Find) before M5 relies on it: which bit it is, and
  whether it is a flag at all or a state number.
- The trigger: *Airborne*, `wram $0072`, that bit, is 1.
- The picture rule's strength map: *Airborne*, **Add every frame**; *Airborne*, Not held,
  **Revert every frame not held** (or Subtract, for a slow fade of the strength only).

## What a trigger is

A **trigger** is a name for a condition on the game's memory. It's a fact about the game, not
about a recipe or a person, so it's kept per game in the library, beside the named areas:
`triggers.json` in the game's folder (one shared file, like `regions.json`, not one per
person).

- **Where:** one of the memories (any target: work RAM first, but reading is cheap
  anywhere) and an address, or a named area from `regions.json` (what Find's Name It
  makes). One or two bytes, as Find does; optionally **one bit** of the first byte.
- **What:** one of two kinds:
  - **A state**, true for as long as it holds: *is N* (for a bit: is 0, is 1). It acts
    like a held button. (Erik's.)
  - **An event**, true for the one frame it happens: *changed*, *went up*, *went down*.
    It acts like a press. (Idea 2's.)
- **Its name**, unique within the game: shown wherever it can be picked.

## Choices (leanings, to be confirmed)

**The engine checks triggers, not the app.** The engine reads them from memory each frame,
before the strength maps step, the same way the app hands it the keys today. So triggers
work with the crash guard's rollbacks and run-aheads, and **a kept moment replays them
exactly**: they come from the game's memory, unlike a key. Read at the frame hook, so they
see memory as the previous frame left it: a frame late, which nobody will see.

**One input system.** In a strength map, a trigger is a third kind of input beside a key and
the game pad: `{"input": {"trigger": "Airborne"}}`. Not held needs nothing new: a state that
isn't true is "up", and a one-press change on a Not held trigger happens when it stops
being true. The UX-22 wording may want trigger words ("while not true") instead of "held"
(open question 3).

**Feedback is the point, and also the risk.** A rule that changes the trigger's own byte
changes the trigger (corrupt Mario's jump state and the picture follows). That's the fun of a
self-corrupting setup, but it can also lock into "always true". The Triggers page shows each
trigger's state live, so you can see it happen.

**A recipe that names a missing trigger** (shared with someone whose library lacks it): the
input is never true, and the panel says which trigger is missing. A shared recipe
(`.s9xrecipe`) carries the definitions of the triggers it uses, and importing one offers to
add them to the game (M6).

## Milestones

Each one is a commit that works on its own, with tests; the numbers come from the roadmap
when one is taken.

1. **M1: Triggers in the engine.** `corrupt/memory_trigger.{h,cpp}`: the trigger (where,
   bit, kind, value, name), checking it against memory, reading and writing
   `triggers.json`, validation. Unit tests with `FakeMemory`: a bit, a byte, two bytes,
   each kind, a named area as the place.
2. **M2: Triggers as strength map inputs.** `MapInput` gets a trigger name; the engine
   checks the game's triggers each frame and treats the true ones as held. Not held, the
   recipe format, the session loading `triggers.json` with the game. Engine tests, and a
   real-core test with a test ROM that flips a bit every N frames.
3. **M3: A Triggers page in the Workshop**, beside Find: the game's triggers as a list
   (name, memory, address, bit, kind, value, and a light that's on while it's true), +
   Trigger, a bin, a tooltip on everything. Find's places list gets **Make a Trigger**
   beside Name It; later the Memory page's selection too.
4. **M4: The Strength Map window.** The Input menu gets **Map to a Trigger ▸** with the
   game's triggers; the input reads *Trigger: Airborne* (with Not held: *Not: Airborne*).
5. **M5: Super Mario World, measured.** The airborne setup above, checked by hand first,
   then `corrupt-smoke` with the pseudo-player: how often the trigger is true, how far the
   picture gets from clean and how fast it comes back, against the same rule without a
   map. An example recipe in `docs/corruption/examples/`.
6. **M6: Sharing.** A shared recipe carries its triggers; a missing one is said in the
   panel.
7. **M7: Triggers as a rule's When** (idea 2 as it was first written): a rule fires *while*
   a trigger is true, or *when* an event trigger happens ("every time you take damage").
   It needs a when-type and the rule editor's When section; its own plan section first.

## Open questions

1. **Events in the first version?** M1 can do *is N* only (enough for Erik's example) and
   leave changed, went up and went down to M7, where idea 2 needs them most.
2. **One name list with named areas, or two?** A trigger on a named area could just be
   "Lives, is 0". Leaning: two lists, the trigger naming the area it reads.
3. **Words for Not held on a trigger:** "Add every frame not held" reads oddly for
   *Airborne*. Perhaps "while false" / "when it stops".
4. **Any memory, or work RAM first?** Find is work RAM only. Leaning: any memory in the
   engine; the page offers work RAM first.
5. **Who owns it.** The window work (M3, M4) is the UX epic's; the engine (M1, M2, M7) and
   Find's *Make a Trigger* touch Mikael's #89. To agree before M3.
