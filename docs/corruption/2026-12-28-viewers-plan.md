# Viewers run the corruption: Twitch chat and other backends (roadmap #54)

**Status (2026-12-28):** V1 to V5 built by Erik (with Claude); V6 to V8 not started. Builds on the remote
control (#53, `2026-11-01-remote-plan.md`), whose *Later* section first described it.

**Goal.** While someone streams the game, their viewers corrupt it: they type `!1` or
`!chaos 80` in chat, at once or as a vote. Twitch chat is the first source. Anything else (a
bot, a Discord bridge, a web page with buttons, a channel point redemption) can be another,
without changing the app.

**An optional extra.** Core features work with nothing outside the app (CLAUDE.md). This one
needs a chat, so it is off by default, in a folder of its own, and nothing else depends on it.

## How others did it

| Who | How | What we take |
|---|---|---|
| [Twitch Plays Pokémon](https://en.wikipedia.org/wiki/Twitch_Plays_Pok%C3%A9mon) (2014) | *Anarchy*: every command runs, in order. *Democracy*: commands are counted, usually for 30 seconds, and the most popular runs. Chat came faster than the game could take, one group stalled it with `start9`, and the Start button had to be throttled | Both ways of deciding; a queue with an end; a wait per viewer; the same command isn't queued twice |
| [Chaos Mod V](https://github.com/gta-chaos-mod/ChaosModV) (GTA V) | Voting is a program of its own (`TwitchChatVotingProxy`), with one receiver a platform (Twitch, Discord). Modes: majority, percentage, anti-majority | The game knows nothing about Twitch; a platform is one small class |
| [Crowd Control](https://developer.crowdcontrol.live/sdk/simpletcp/index.html) | A service the game connects *out* to. Each request has an id, a viewer and an effect; the game answers with that id: done, failed, unavailable, try again. An answer is expected within about 5 seconds | The app connects out, so no port is opened; every request is answered, so a backend can give points back |
| [Interact Box 98](https://vexjolteon.itch.io/interact-box-98) | Chat runs a whole Windows machine; its maker says to never run it outside a virtual one | A short fixed list of actions, never files or painting |

**Twitch itself.** Twitch [recommends EventSub](https://dev.twitch.tv/docs/chat/irc-migration/)
for new bots, which needs a registered app and a sign-in. Its older
[IRC chat](https://dev.twitch.tv/docs/chat/irc/) is still there and not called deprecated, and it lets
anyone read a channel without signing in, by the name `justinfan` and a number. That isn't in
Twitch's documentation, only in its developer forum and in most chat libraries; tried on
2026-12-28, it works. So the first version reads chat that way: type a channel name, done. No
account, no key to keep safe, and the app *can't* write in the chat. If Twitch ever stops it,
one class is replaced (V7).

## Shape

```
 Twitch chat ──▶ TwitchChat ─┐ (Protocol: text in, Messages out)
 a backend  ◀──▶ Backend    ─┼─▶ Director ──▶ Game ──▶ remote::Control ──▶ the session
 the next one ─▶ …          ─┘  who may, waits,  (6 lines an      (#53's list
                                queue or vote     action)          of actions)
└ qt/src/crowd: one socket ┘└──── crowd/: no Qt, no engine ────┘└ qt/src/crowd ┘
```

- **`crowd/`** is a folder beside `corrupt/`, plain C++ with no Qt, no engine and no emulator.
  `tools/engine_boundary_check.sh crowd` fails a file in it that includes anything of ours from
  outside it. Time is an argument, so every test is instant.
  - `types.h`: `Message` (who said what), `Action` (one of eight), `Answer`, `GameView`.
  - `Protocol`: what is specific to one service: its address, its greeting, how its text
    becomes messages. **A new service is one of these** and nothing else.
  - `Director`: the rules, the same for every source.
  - `Game`: the two calls it needs of a game: what it looks like, and do this.
- **`qt/src/crowd/`** carries it: `CrowdLine` (one WebSocket: connects, comes back with longer
  and longer waits, notices a dead line), `CrowdGame` (`Game` on #53's `remote::Control`),
  `CrowdHub` (puts them together) and `ViewersPage` in the Workshop.
- **The rest of the app** gets three touches: the hub is made in `CorruptionDock`, the page is
  added to the Workshop, and the settings are one line in the settings file.

## What a viewer can do

| Typed | Does | Who, unless changed |
|---|---|---|
| `!1` to `!9` (`1` in a vote) | presses the recipe's button | everyone |
| `!chaos 80` | sets Chaos (never above the streamer's limit) | everyone |
| `!reroll` | re-rolls | everyone |
| `!strength 2 50` | sets rule 2's strength | moderators |
| `!rule 2 off` | a rule on or off | moderators |
| `!normal` | back to normal, staying here | moderators |
| `!corrupt off` | corruption on or off | moderators |
| `!crashed` | It Crashed: go back | moderators |

Each can be set to everyone, subscribers (and VIPs), moderators, only the streamer, or nobody.
**Never:** painting, files, recipes, settings.

## Design choices

- **Two ways to decide.** *At once*: commands wait in line and run one at a time, some
  seconds apart (5), so each can be seen. *Vote*: the first vote opens a round (20 s), the
  last thing a viewer says is their vote, the most votes win and a tie goes to the one named
  first. No rounds run while nobody votes.
- **What only moderators may do runs at once**, also during a vote: *back to normal* can't
  wait 20 seconds.
- **The line is short** (20), and a command already in it isn't added again: a flood can't
  fill the next ten minutes. When the game stops, the line and the round are emptied.
- **A wait per viewer** (30 s) after a command of theirs was taken; not in a vote, where each has
  one vote anyway. A refused command costs no wait. Moderators have none.
- **Checked twice:** when it is said and when it runs, as the recipe can change in between.
- **Names come from strangers.** They are cleaned (length, control characters, text direction
  marks, `<>&`) before they are shown, and are never written to the library, which is shared.
- **Shared Chat:** someone from another channel's chat counts as everyone, whatever their
  badges say there.
- **The same message twice** (a line that came back) runs once, by its id.
- **A backend's address** may be `ws://` only on this computer; anywhere else it must be `wss://`.
  It is trusted to say who is a moderator: the streamer typed its address.
- **Pause** on the page stops listening to viewers at once without disconnecting.

## The protocol for other backends

The app connects to the backend's WebSocket. Each message is one JSON object.

```
app     → {"hello": 1, "app": "snes9x-corruption"}
app     → {"status": {"running": true, "game": "...", "chaos": 0.5, "mode": "vote",
            "buttons": [{"key": 1, "label": "Swap"}], "rules": ["..."],
            "commands": [{"say": "!chaos 80", "who": "everyone"}],
            "vote": {"ends_in": 12, "options": [{"say": "!1", "text": "Swap", "votes": 3}]},
            "waiting": 0, "last": "Ann: pressed Swap"}}        (when something changed)
backend → {"id": "77", "viewer": {"id": "u1", "name": "Ann", "role": "subscriber"},
            "say": "!chaos 80"}
app     → {"id": "77", "result": "waiting"}                     then, when it runs,
app     → {"id": "77", "result": "done"}
```

- `role`: `viewer` (or left out), `subscriber`, `moderator`, `streamer`.
- `"direct": true` skips the vote and the viewer's wait, for something paid for. *Nobody* still
  means nobody, and the line's pace still counts.
- `result`: `done`, `waiting` (in line; another answer follows), `voted`, `later` (with
  `"again_in"` seconds), `refused` or `failed` (with `"why"`). A backend that took points gives them back on
  the last three.

## Milestones

1. **V1 The director:** types, commands, who may, waits, the line, the vote, answers. No network.
2. **V2 Twitch chat:** the IRC text, badges to roles, PING, RECONNECT, names, Shared Chat.
3. **V3 Other backends:** the protocol above.
4. **V4 The line:** one WebSocket for both, tested against a server in the test.
5. **V5 In the app:** the hub, the settings and the Viewers page.

Later, each on its own:

- **V6 An overlay** for the stream: a page OBS shows, with the buttons and the votes. Until then the
  streamer tells viewers what the buttons do.
- **V7 Sign in with Twitch** (device code, no secret in the app): channel points and bits, and
  answers in chat, through EventSub.
- **V8 Crowd Control:** a `Protocol` for its messages. Its requests name effects, not chat
  lines, and it needs a game pack on their side.
- Percentage and anti-majority votes, as Chaos Mod V has.

## Tests

- `tests/crowd/`: the director with a fake game and a clock of its own; the Twitch text from
  Twitch's documentation; the backend's messages, broken ones too.
- `tests/qt/`: the line against a local WebSocket server (drops, silence, coming back), the page
  with a fake hub.
- By hand: QA 87, a real channel.

## How it went

V1 to V5, 2026-12-28.

- **Reading Twitch without signing in works.** Tried live over TLS as `justinfan<number>`: welcomed,
  joined, and the room's state came back. Twitch doesn't document it, so it can stop working; V7 is
  the way out. No real chat line from a real viewer has gone through the app yet (QA 87, step 7).
- **The whole way, in the UI tour:** the real app and session against `tools/viewers_backend.py`. A
  moderator started corruption, a viewer set Chaos to 35%, a moderator turned rule 1 off, and a
  viewer's `!normal` was refused. The backend got an answer for each.
- **How separate it came out:** `crowd/` includes only the standard library and the JSON one, and
  `engine_boundary_check.sh crowd` keeps it so. Outside `crowd/` and `qt/src/crowd/` the app has a
  page, a setting, one line in the control interface, and the place in `CorruptionDock` that makes it.
- **Not measured:** how it feels with a real stream's delay, and with many viewers at once. The
  times (5 s between commands, 30 s per viewer, 20 s votes) are guesses from what others use.
- **Found on the way:** the Workshop button didn't reopen on the Triggers page: its limit was still
  at Sound. Fixed for both.
