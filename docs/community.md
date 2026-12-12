# Sharing events and prefabs on the community server

EventLab shares published events and Blueprint Builder prefabs through the CommunityGarage community server
(repository `CommunityTunes&LiveriesServer`, `eventlab.js`), the same server, accounts and moderation as shared tunes
and liveries.

## In the game

- **SHARE**: an event from its event page (PUBLISH, then SHARE; its test drive has to be done), a prefab with X in MY
  PREFABS. The local PUBLISH stays as it is. The note after sharing gives the share's code.
- **EVENTS** (the hub's big tile): tabs COMMUNITY EVENTS (it opens on this), MY EVENTS, FAVORITES, HISTORY, in the
  MY EVENTS layout (description, the picture in the middle with the event's kind, length and objects on a band, EVENT
  STATS: creator, downloads, location, popularity; a row of tiles). A: race it (fetched to `community\<id>.json`, not
  added to MY EVENTS; an event made on the other map travels there first). X: report. Y: FAVORITES in or out. View:
  the search menu (EVENT NAME, CREATOR, SHARE CODE, SEARCH). Menu: SORT SELECTION (LATEST, POPULARITY, DOWNLOADS).
  The search and the order reset when EVENTS is left. Tiles show a spinner till their picture comes.
- **PREFABS**: tabs COMMUNITY PREFABS (a grid; A downloads into MY PREFABS, a name that's taken gets a number and one
  downloaded before isn't saved again; X report; Y takes one of yours off the server) and MY PREFABS.
- **FAVORITES** and **HISTORY** (raced, newest first, 50) are kept on the PC: `community\favorites.json`,
  `community\history.json` (arrays of {id, title, creator, info, description, track, code, popularity}). Each picture
  shown is kept in `community\pictures\<id>.img`, so these show with the server away. A favourite is told to the server
  too (POPULARITY).
- The server and the player's key are the CommunityGarage mod's: `<azimuth>\communitygarage\server.ini` (`[server]`
  host, port, scheme, path_prefix, insecure_tls) and `communitygarage\account.ini` (`[account]` key). Without
  CommunityGarage, EventLab.ini's `[Community] Host` (default the community server) and no key: browsing, downloading
  and racing work, sharing, reporting and favourites on the server don't (SHARE says why).
- Requests run on threads of EventLab's (WinHTTP), never the game's. What comes back is checked as EventLab's own files
  are (answers at most 4 MB, pictures 1 MB, files within the editor's limits).

## The server's EventLab requests

Every request carries the player's key as every CommunityGarage request does (`X-CT-Key`, and `X-CT-Name`: the
creator name), so accounts, rate limits and bans apply as they do. Reads (list, item, picture) are answered without a
key too. Answers are JSON (`Content-Type: application/json`) except pictures. Paths:

| Request | Body / query | Answer |
|---|---|---|
| `POST /eventlab/share` | JSON `{ "kind": "event" or "prefab", "title", "description", "data": <the file as EventLab saves it>, "picture": <base64 JPEG> }` | `200 {"id": N, "code": "123456789"}`; `400 {"error": "..."}` (refused: says why); `429` (daily limit) |
| `GET /eventlab/list?kind=event&page=<n>` | `q=<text>` (title, description, creator, or a share code); `by=name\|creator\|code` (q only there); `name=`, `creator=`, `code=` (all that are given); `sort=latest\|popularity\|downloads`; `mine=1` | `{"items": [ {id, code, kind, title, description, creator, date, downloads, favorites, popularity, favorite, mine, info} ], "more": bool}`; 50 a page, newest first unless sorted (ties newest first); hidden ones left out (but `mine=1` lists all of the player's own, with `hidden`) |
| `GET /eventlab/item/<id>` | | the `data` object as uploaded; counts a download (once per account; not without a key) |
| `GET /eventlab/picture/<id>.jpg` (or `.png`) | | the picture |
| `POST /eventlab/report/<id>` | | `{"reports": total}`; as liveries: one vote per account and per address, new accounts' count for little, hidden at the threshold |
| `POST /eventlab/remove/<id>` | | `{"ok": true}`; the uploader's own only |
| `POST /eventlab/update/<id>` | as share (the same `kind`) | `200 {"id": N, "code": "..."}` (the same id and code); the uploader's own only (`403` otherwise, `404` if it's gone); checked as a share, no daily upload used; its file, title, description, info and picture replaced; its date, downloads, favourites, reports and hiding kept (`meta.updated` set) |
| `POST /eventlab/favorite/<id>` | `{"on": true/false}` | `{"favorites": n, "popularity": 0..5}`; events only, one per account |

- Updating: a shared file keeps its `share_code` through later saves. SHARE on an event the player shared (the file has a code and they're its creator) asks UPDATE or SHARE AS NEW; UPDATE finds the player's share with that code (`list?mine=1&code=`) and sends `update/<id>`, or shares it as new when they have none with it (removed, or someone else's).
- `code`: the share code, 9 digits, from the file number by a fixed scramble ((id × A + B) mod 10⁹, A prime to 10), so
  each share has its own and none is reused; `SHARE_CODE_A` / `SHARE_CODE_B` change it (only before anything's shared).
- `popularity`: stars from the favourites: 0–5 none, 6–15 one, 16–25 two, 26–40 three, 41–60 four, over 60 five.
- `info` (made by the server from `data`, for the tiles): an event's `{type: "circuit"/"sprint", length (m), laps,
  gates, props, track}`; a prefab's `{props, track}` (`track`: the map, 542 the mainland, 549 Storm Island).

Stored as the store's files with kind `eventlab-event` / `eventlab-prefab` (owner, meta: title, description, info;
payload: the JSON; preview: the picture; `favoritedBy`, `downloadedBy`), so reports, hiding, the admin page and
`admin.js hide/unhide/remove` work on them as on liveries.

## What the server checks (every upload; anything else is refused)

- `kind` is `event` or `prefab`; `title` 1..40 characters, `description` 0..300, both through `banned-words.txt`.
- `picture`: a well-formed JPEG (`checkJpeg`: SOI, segments that fit, a frame header, EOI), at most 600 KB and 2048 px.
  (CommunityGarage's own thumbnails stay PNG.)
- `data`, an event (`"format": "EventLab layout"`, version 1): `props` 0..400, each `{name: string 1..80 of
  [A-Za-z0-9_:. -], pos: 3 finite numbers within ±20000, rot: 3 finite numbers within ±720, solid?: bool}`; `route`
  with `type` "circuit"/"sprint", `title` / `description` (as above), `gates` 2..100 (`pos` 3 numbers, `yaw` number,
  `half` 0.5..50), `line` 0..60000 numbers (a multiple of 3, each finite within ±20000), `laps` 1..50, `drivatars`
  0..11, `tod` / `weather` small integers, EVENT SETTINGS (each optional: `car_class` -1..5,
  `car_division` 0..100000, `race_drivatars` -1..11, `race_weather` / `race_tod` 0..4), `tested` must be 1; `track` a map id. Unknown keys are dropped; strings are
  length-limited.
- `data`, a prefab (`"format": "EventLab prefab"`, version 1): `props` 1..400 as above, positions within ±500 of 0.
- New accounts: the same daily limit as other uploads (`accounts.checkUpload`).
- The whole body under `MAX_BODY_BYTES`. Behind proxies, the client's address is the X-Forwarded-For hop
  `TRUST_PROXY_HOPS` from the right (default 1).
