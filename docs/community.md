# Sharing events and prefabs on the community server

EventLab shares published events and Blueprint Builder prefabs through the CommunityGarage community server
(repository `CommunityTunes&LiveriesServer`), the same server, accounts and moderation as shared tunes and liveries.

## In the game

- **SHARE** (event page, once the event's test drive is done; and on a prefab in PREFABS): uploads it. The local
  PUBLISH stays as it is.
- **COMMUNITY** tile on the EventLab hub, beside MY EVENTS: two tabs, EVENTS and PREFABS, a grid of tiles (picture,
  title, creator) with search, newest first. A: download (an event goes into MY EVENTS, a prefab into PREFABS; a name
  that's taken gets a number). X: report. Y on one of your own: remove it from the server.
- The server and the player's key are the CommunityGarage mod's: `<azimuth>\communitygarage\server.ini` (`[server]`
  host, port, scheme) and `communitygarage\account.ini` (`[account]` key; older versions kept it in server.ini). No
  CommunityGarage: the tile and SHARE say so.
- Requests run on a thread of EventLab's (WinHTTP), never the game's.

## The server's EventLab requests

Every request carries the player's key as every CommunityGarage request does (`X-CT-Key`, and `X-CT-Name`: the
creator name), so accounts, rate limits and bans apply as they do. Answers are JSON (`Content-Type: application/json`)
except pictures. Paths:

| Request | Body / query | Answer |
|---|---|---|
| `POST /eventlab/share` | JSON `{ "kind": "event" or "prefab", "title", "description", "data": <the file as EventLab saves it>, "picture": <base64 PNG> }` | `200 {"id": N}`; `400 {"error": "..."}` (refused: says why); `429` (daily limit) |
| `GET /eventlab/list?kind=event&q=<text>&page=<n>&mine=1` | | `{"items": [ {id, kind, title, description, creator, date, downloads, mine, info} ], "more": bool}`; 24 a page, newest first; hidden ones left out (but `mine=1` lists all of the player's own, hidden or not, with `hidden`) |
| `GET /eventlab/item/<id>` | | the `data` object as uploaded; counts a download (once per account) |
| `GET /eventlab/picture/<id>.png` | | the PNG |
| `POST /eventlab/report/<id>` | | `{"reports": total}`; as liveries: one vote per account and per address, new accounts' count for little, hidden at the threshold |
| `POST /eventlab/remove/<id>` | | `{"ok": true}`; the uploader's own only |

`info` (made by the server from `data`, for the tiles): an event's `{type: "circuit"/"sprint", length (m), laps,
gates, props}`; a prefab's `{props}`.

Stored as the store's files with kind `eventlab-event` / `eventlab-prefab` (owner, meta: title, description; payload:
the JSON; preview: the PNG), so reports, hiding, the admin page and `admin.js hide/unhide/remove` work on them as on
liveries.

## What the server checks (every upload; anything else is refused)

- `kind` is `event` or `prefab`; `title` 1..40 characters, `description` 0..300, both through `banned-words.txt`.
- `picture`: a well-formed PNG (`checkPng`), at most 600 KB and 2048 px.
- `data`, an event (`"format": "EventLab layout"`, version 1): `props` 0..400, each `{name: string 1..80 of
  [A-Za-z0-9_:. -], pos: 3 finite numbers within ±20000, rot: 3 finite numbers within ±720, solid?: bool}`; `route`
  with `type` "circuit"/"sprint", `title` / `description` (as above), `gates` 2..100 (`pos` 3 numbers, `yaw` number,
  `half` 0.5..50), `line` 0..60000 numbers (a multiple of 3, each finite within ±20000), `laps` 1..50, `drivatars`
  0..11, `tod` / `weather` small integers, `tested` must be 1. Unknown keys are dropped; strings are length-limited.
- `data`, a prefab (`"format": "EventLab prefab"`, version 1): `props` 1..400 as above, positions within ±500 of 0.
- New accounts: the same daily limit as other uploads (`accounts.checkUpload`).
- The whole body under `MAX_BODY_BYTES`.
