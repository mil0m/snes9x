#!/usr/bin/env python3
"""A long day's work on the docs site: a page with a card per finished piece, and a page of its own for each,
with its clips, how it was proven, and a question whose answer is saved on the server.

    tools/site/day_page.py <day> --add < entry.json    adds an entry (or a list of them), or puts it in the place
                                                       of the one with the same id
    tools/site/day_page.py <day> --log "<words>"       adds a line to the day's running log
    tools/site/day_page.py <day> --build               builds build/site/day/<day>.html and its pages
    tools/site/day_page.py <day> --deploy              the same, then copies them to the server
    tools/site/day_page.py <day> --answers             the answers given so far, read from the server
    tools/site/day_page.py <day> --done <id> "<words>" marks a card as dealt with ("Merged")

After Order of Frost's tools/day_page.py. <day> is a spec, docs/corruption/days/<day>.json:
{"date", "title", "lead", "log": [["12:40", "words"], ...], "entries": [...]}. An entry:

    {"id": "call-it-twice",        part of the address; answers are kept by it, never reuse one
     "at": "12:40",                when it was finished (stamped when missing)
     "kind": "rom",                ram | rom | safe | keep: the docs page's four colours
     "state": "works",             works | measured | failed | found | tool
     "title": "...", "say": "...", the card: a title and one or two sentences
     "body": "Markdown ...",       the page: what it does, how to try it, how it was proven
     "videos": [["file.mp4", "caption"], ...], "shots": [["file.png", "caption"], ...]
     "poster": "file.jpg",         the card's picture (default: a frame of the first clip, or the first shot)
     "still": 3.5,                 the second of the first clip the card shows
     "ask": "Merge it?", "options": [["yes", "Yes"], ...]}   every entry asks something

Clips and shots are game art: they lie in build/day-media/<day>/ and are never committed. The server
(DAY_SERVER, default milom-server) keeps the answers outside the site's folder, so a deploy never touches them.
Needs Python's `markdown` and ffmpeg.
"""
import datetime
import html
import json
import os
import re
import shutil
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SPECS, SITE = os.path.join(REPO, "docs", "corruption", "days"), os.path.join(REPO, "build", "site")
SERVER, FOLDER = os.environ.get("DAY_SERVER", "milom-server"), "snes9x-docs"
KINDS = {"rule": "Rules", "ram": "Memory while you play", "rom": "Code and data", "safe": "Staying playable", "keep": "Keeping and finding"}
STATES = {"works": "Works", "measured": "Measured", "failed": "Didn't help", "found": "Bug found", "tool": "Tool"}
OPTIONS = [["yes", "Yes, merge it"], ["change", "Yes, with a change"], ["no", "No"]]
FONTS = ("https://fonts.googleapis.com/css2?family=Bricolage+Grotesque:opsz,wght@12..96,500;12..96,700;12..96,800"
         "&family=JetBrains+Mono:wght@500&family=Source+Sans+3:wght@400;600&display=swap")


def still_at(entry, clip):
    """Where the still is taken, never past the clip's end."""
    out = subprocess.run(["ffprobe", "-v", "error", "-show_entries", "format=duration", "-of", "csv=p=0", clip], capture_output=True, text=True).stdout.strip()
    return str(min(float(entry.get("still", 2)), max(0.0, float(out or 0) - 0.5)))


def esc(text):
    return html.escape(str(text), quote=True)


def path_of(day):
    return os.path.join(SPECS, day + ".json")


def load(day):
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,60}", day) or not os.path.isfile(path_of(day)):
        sys.exit(f"no day named {day} in docs/corruption/days/")
    with open(path_of(day), encoding="utf-8") as fh:
        return json.load(fh)


def save(day, spec):
    with open(path_of(day), "w", encoding="utf-8") as fh:
        json.dump(spec, fh, ensure_ascii=False, indent=1)
        fh.write("\n")


def wrong_with(entry):
    wrong = [f"no {key!r}" for key in ("id", "kind", "state", "title", "say", "ask") if not entry.get(key)]
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]{0,60}", entry.get("id", "")):
        wrong.append("the id is lower case letters, numbers and dashes")
    if entry.get("kind") not in KINDS:
        wrong.append(f"kind is one of {', '.join(KINDS)}")
    if entry.get("state") not in STATES:
        wrong.append(f"state is one of {', '.join(STATES)}")
    return wrong


def add(spec, entries, now):
    for entry in entries:
        old = next((i for i, e in enumerate(spec["entries"]) if e["id"] == entry.get("id")), None)
        entry.setdefault("at", now if old is None else spec["entries"][old]["at"])
        if wrong := wrong_with(entry):
            sys.exit(f"{entry.get('id')}: {'; '.join(wrong)}")
        if old is None:
            spec["entries"].append(entry)
        else:
            spec["entries"][old] = entry


def page(title, body, up, script=""):
    return (f'<!doctype html>\n<html lang="en"><head><meta charset="utf-8">'
            f'<meta name="viewport" content="width=device-width, initial-scale=1"><title>{esc(title)}</title>'
            f'<link rel="preconnect" href="https://fonts.googleapis.com"><link rel="preconnect" href="https://fonts.gstatic.com" crossorigin>'
            f'<link href="{esc(FONTS)}" rel="stylesheet"><link rel="stylesheet" href="{up}site.css"><link rel="stylesheet" href="{up}day.css">'
            f'</head><body><div class="wrap">{body}</div>{script}</body></html>\n')


def copied(day, file):
    """A file of the day's media copied into the site; its address from the site's root, or None (said on stderr)."""
    source = os.path.join(REPO, "build", "day-media", day, file)
    if not os.path.isfile(source):
        print(f"day: no file {source}", file=sys.stderr)
        return None
    rel = f"day/{day}/media/{file}"
    os.makedirs(os.path.dirname(os.path.join(SITE, rel)), exist_ok=True)
    shutil.copy2(source, os.path.join(SITE, rel))
    return rel


def poster(day, entry):
    """(the card's picture from the site's root, whether it is a window rather than a game screen)."""
    if entry.get("poster"):
        return copied(day, entry["poster"]), entry["poster"].endswith(".png")
    if entry.get("videos"):
        source = os.path.join(REPO, "build", "day-media", day, entry["videos"][0][0])
        rel = f"day/{day}/media/{entry['id']}-card.jpg"
        if os.path.isfile(source):
            os.makedirs(os.path.dirname(os.path.join(SITE, rel)), exist_ok=True)
            subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-ss", still_at(entry, source), "-i", source,
                            "-frames:v", "1", "-q:v", "3", os.path.join(SITE, rel)], check=False)
            if os.path.isfile(os.path.join(SITE, rel)):
                return rel, False
    if entry.get("shots"):
        return copied(day, entry["shots"][0][0]), True
    return None, False


def media(day, entry):
    parts = []
    for file, caption in entry.get("videos", []):
        if rel := copied(day, file):
            still = rel.rsplit(".", 1)[0] + "-still.jpg" # some clips begin black
            subprocess.run(["ffmpeg", "-nostdin", "-v", "error", "-y", "-ss", still_at(entry, os.path.join(SITE, rel)), "-i", os.path.join(SITE, rel),
                            "-frames:v", "1", "-q:v", "3", os.path.join(SITE, still)], check=False)
            parts.append(f'<figure><video controls loop playsinline preload="none" poster="../../{esc(still)}" src="../../{esc(rel)}"></video><figcaption>{esc(caption)}</figcaption></figure>')
    window = ' class="window-shot"'
    for file, caption in entry.get("shots", []):
        if rel := copied(day, file):
            parts.append(f'<figure{"" if file.endswith(".gif") else window}><img alt="{esc(caption)}" loading="lazy" src="../../{esc(rel)}"><figcaption>{esc(caption)}</figcaption></figure>')
    return "".join(parts)


def options(entry):
    return [tuple(o) for o in entry.get("options", OPTIONS)]


def askbox(day, entry):
    buttons = "".join(f'<button type="button" data-pick="{esc(k)}" aria-pressed="false">{esc(words)}</button>' for k, words in options(entry))
    return (f'<section class="ask" data-day="{esc(day)}" data-id="{esc(entry["id"])}"><h2>{esc(entry["ask"])}</h2><div class="row">{buttons}</div>'
            f'<textarea aria-label="Your words" placeholder="Anything to change, or your own idea"></textarea>'
            f'<p class="says" role="status">Your answer is saved as you give it.</p></section>')


ASK_JS = """<script>
(function () {
  var box = document.querySelector(".ask"), note = box.querySelector("textarea"), says = box.querySelector(".says"), pick = "", timer = 0;
  var api = "../../api/review/" + box.dataset.day;
  function paint() { box.querySelectorAll("button").forEach(function (b) { b.setAttribute("aria-pressed", b.dataset.pick === pick); }); }
  function send() {
    var answer = {}; if (pick) answer.pick = pick; if (note.value.trim()) answer.note = note.value;
    says.textContent = "Saving";
    fetch(api, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ item: box.dataset.id, answer: answer }) })
      .then(function (r) { if (!r.ok) throw 0; says.textContent = answer.pick || answer.note ? "Saved. You can still change it." : "Taken back."; })
      .catch(function () { says.textContent = "Not saved yet, trying again"; clearTimeout(timer); timer = setTimeout(send, 8000); });
  }
  box.addEventListener("click", function (e) { var b = e.target.closest("[data-pick]"); if (!b) return; pick = pick === b.dataset.pick ? "" : b.dataset.pick; paint(); send(); });
  note.addEventListener("input", function () { clearTimeout(timer); timer = setTimeout(send, 900); });
  fetch(api, { cache: "no-store" }).then(function (r) { return r.json(); }).then(function (d) {
    var a = (d.items || {})[box.dataset.id]; if (!a || pick || note.value) return;
    pick = a.pick || ""; note.value = a.note || ""; paint(); says.textContent = "Saved. You can still change it.";
  }).catch(function () {});
})();
</script>"""

DAY_JS = """<script>
(function () {
  var cards = [].slice.call(document.querySelectorAll(".cards a")), picks = [].slice.call(document.querySelectorAll(".pickers button")), now = location.hash.slice(1);
  function show() {
    var seen = 0;
    picks.forEach(function (b) {
      b.setAttribute("aria-pressed", b.dataset.show === now);
      var n = b.querySelector("span"); if (n) n.textContent = cards.filter(function (c) { return c.dataset.at === b.dataset.show; }).length;
    });
    cards.forEach(function (c) { c.hidden = !(now === "" || c.dataset.kind === now || c.dataset.at === now); if (!c.hidden) seen++; });
    document.querySelector(".sum").textContent = seen + (seen === 1 ? " card" : " cards");
  }
  if (!picks.some(function (b) { return b.dataset.show === now; })) now = "";
  picks.forEach(function (b) { b.addEventListener("click", function () { now = b.dataset.show; history.replaceState(null, "", now ? "#" + now : location.pathname); show(); }); });
  show();
  addEventListener("pageshow", function () {
    fetch("../api/review/" + document.querySelector(".day").dataset.day, { cache: "no-store" }).then(function (r) { if (!r.ok) throw 0; return r.json(); }).then(function (d) {
      cards.forEach(function (c) {
        if (c.dataset.at === "done") return;
        var a = (d.items || {})[c.dataset.id] || {}, note = (a.note || "").trim(), at = c.querySelector(".at");
        c.dataset.at = a.pick || note ? "sent" : "open";
        at.textContent = a.pick ? "Answered: " + (JSON.parse(at.dataset.picks)[a.pick] || a.pick) + (note ? ", with a comment" : "") : note ? "Answered with a comment" : "Your call";
      });
      show();
    }).catch(function () { document.querySelector(".unread").hidden = false; });
  });
})();
</script>"""


def build(day):
    import markdown
    spec = load(day)
    entries, cards = spec["entries"], []
    os.makedirs(os.path.join(SITE, "day", day), exist_ok=True)
    for name in ("site.css", "day.css"):
        shutil.copy2(os.path.join(REPO, "docs", "site", name), os.path.join(SITE, name))
    for i, e in enumerate(entries):
        pic, wide = poster(day, e)
        at = "done" if e.get("done") else "open"
        words = f'Done: {e["done"]}' if e.get("done") else "Your call"
        meta = f'{KINDS[e["kind"]]} · {STATES[e["state"]]} · {e["at"]}'
        cards.append(f'<a class="{e["kind"]}" href="{day}/{e["id"]}.html" data-id="{e["id"]}" data-kind="{e["kind"]}" data-at="{at}">'
                     + (f'<span class="pic{" wide" if wide else ""}"><img alt="" loading="lazy" src="../{esc(pic)}"></span>' if pic else "")
                     + f'<b>{esc(e["title"])}</b><span class="say">{esc(e["say"])}</span><span class="meta">{esc(meta)}</span>'
                     f'<span class="at" data-picks="{esc(json.dumps(dict(options(e))))}">{esc(words)}</span></a>')
        step = lambda j, word: f'<a href="{entries[j]["id"]}.html">{word}: {esc(entries[j]["title"])}</a>' if 0 <= j < len(entries) else "<span></span>"
        body = (f'<main class="piece {e["kind"]}"><p class="back"><a href="../{day}.html">{esc(spec["title"])}</a></p><h1>{esc(e["title"])}</h1>'
                f'<p class="meta">{esc(meta)}</p><p class="lede">{esc(e["say"])}</p>{media(day, e)}'
                f'{markdown.markdown(e.get("body", ""), extensions=["tables", "fenced_code"])}{askbox(day, e)}'
                f'<nav class="steps" aria-label="Other pieces">{step(i - 1, "Before")}{step(i + 1, "Next")}</nav></main>')
        with open(os.path.join(SITE, "day", day, e["id"] + ".html"), "w", encoding="utf-8") as fh:
            fh.write(page(e["title"], body, "../../", ASK_JS))
    kinds = "".join(f'<button type="button" data-show="{k}" aria-pressed="false">{esc(words)}</button>'
                    for k, words in KINDS.items() if any(e["kind"] == k for e in entries))
    stands = "".join(f'<button type="button" data-show="{k}" aria-pressed="false">{words} <span></span></button>'
                     for k, words in (("open", "Unanswered"), ("sent", "Answered"), ("done", "Done")))
    log = "".join(f"<li><time>{esc(at)}</time><div>{esc(words)}</div></li>" for at, words in reversed(spec.get("log", [])))
    body = (f'<main class="day" data-day="{day}"><p class="back"><a href="../index.html">Snes9x Corruptions</a></p><h1>{esc(spec["title"])}</h1>'
            f'<p class="lede">{esc(spec["lead"])}</p><p class="meta unread" hidden>Your answers could not be read just now, so a card may say "Your call" although you have answered it.</p>'
            f'<div class="pickers"><button type="button" data-show="" aria-pressed="true">All</button>{stands}</div><div class="pickers">{kinds}</div>'
            f'<p class="sum"></p><div class="cards">{"".join(cards)}</div>' + (f'<h2>The log</h2><ol class="log">{log}</ol>' if log else "") + "</main>")
    with open(os.path.join(SITE, "day", day + ".html"), "w", encoding="utf-8") as fh:
        fh.write(page(spec["title"], body, "../", DAY_JS))
    print(f"{day}: {len(entries)} pieces, {SITE}/day/{day}.html")


def deploy(day):
    """Only the day's pages: the rest of the site is the homelab repo's deploy.sh."""
    subprocess.run(["ssh", SERVER, f"mkdir -p {FOLDER}/site/day"], check=True)
    subprocess.run(["rsync", "-a", "--delete", f"{SITE}/day/{day}/", f"{SERVER}:{FOLDER}/site/day/{day}/"], check=True)
    subprocess.run(["rsync", "-a", f"{SITE}/day/{day}.html", f"{SERVER}:{FOLDER}/site/day/"], check=True)
    subprocess.run(["rsync", "-a", f"{SITE}/day.css", f"{SERVER}:{FOLDER}/site/"], check=True)
    print(f"deployed: /day/{day}.html")


def answers(day):
    out = subprocess.run(["ssh", SERVER, f"cat {FOLDER}/reviews/{day}.json 2>/dev/null || echo '{{}}'"], capture_output=True, text=True, check=True).stdout
    given = json.loads(out).get("items", {})
    for e in load(day)["entries"]:
        a = given.get(e["id"]) or {}
        words = dict(options(e)).get(a.get("pick"), a.get("pick")) or "(no answer)"
        print(f"{e['id']}: {e['title']}\n   {e['ask']} {words}" + (f"\n   words: {a['note']}" if a.get("note") else ""))


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    day, what, rest = sys.argv[1], sys.argv[2], sys.argv[3:]
    if what == "--answers":
        return answers(day)
    if what in ("--build", "--deploy"):
        build(day)
        return deploy(day) if what == "--deploy" else None
    spec, now = load(day), datetime.datetime.now().strftime("%H:%M")
    if what == "--add":
        given = json.load(sys.stdin)
        add(spec, given if isinstance(given, list) else [given], now)
    elif what == "--log" and len(rest) == 1:
        spec.setdefault("log", []).append([now, rest[0]])
    elif what == "--done" and len(rest) == 2:
        entry = next((e for e in spec["entries"] if e["id"] == rest[0]), None) or sys.exit(f"no piece {rest[0]}")
        entry["done"] = rest[1]
    else:
        sys.exit(__doc__)
    save(day, spec)
    print(f"{day}: {len(spec['entries'])} pieces, {len(spec.get('log', []))} log lines")


if __name__ == "__main__":
    main()
