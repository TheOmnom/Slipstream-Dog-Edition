# Slipstream External API Overlay Documentation

**Slipstream - Dog Edition** includes an optional, resizable in-viewer **External Overlay** window backed by a localhost-only HTTP/JSON API. External tools — such as real-time voice/chat translators, closed-captioning scripts, alerts, music "now playing" widgets, or stream notifications — can push styled text straight into the viewer overlay without needing window-capture hacks.

---

## Opening & Docking the Overlay

1. **Menu bar:** Open **Avatar → External Overlay...** (or click **Open Overlay Window** in **Preferences (`Ctrl+P`) → Extras → External API Overlay**).
2. **Add to a Toolbar / Dock:** Right-click any toolbar dock (or open **Toolbar Buttons...** / **Toybox**) and drag the **Overlay** button onto whichever dock you want — just like Chat, Inventory, People, or Auto-Fish. Clicking the docked button toggles the overlay open and closed and lights up while it is open.

### Window Controls
- **Resizable edges/corners:** Drag any edge or corner (enabled when *Click-through* is unchecked).
- **Opacity slider (bottom-left):** Drag smoothly from `0.00` (fully transparent backdrop with drop-shadowed text) to `1.00` (solid dark backdrop). Saved automatically.
- **Clear button:** Clears current overlay text.
- **Click-through checkbox (bottom-right):** When checked, hides the titlebar, resize borders, opacity slider, and Clear button, and passes all mouse clicks, drags, hovers, right-clicks, and scroll-wheel events straight through to the 3D world or windows underneath. **The Click-through checkbox itself never becomes click-through**, so you can always uncheck it to move, resize, or adjust opacity again.

---

## Security & Network Binding

- Binds strictly to **`127.0.0.1`** (`INADDR_LOOPBACK`) — never exposed to your LAN or the internet.
- Default port: **`47621`** (configurable in **Preferences → Extras** or Debug Setting `SlipstreamExternalOverlayPort`; valid range `1024`–`65535`).
- Can be enabled/disabled live via `SlipstreamExternalOverlayApiEnabled` (or **Preferences → Extras**).
- CORS headers (`Access-Control-Allow-Origin: *`) are included so browser tools / Electron overlays running locally can talk to it directly.
- Request bodies are capped at **8 MiB** (for images + JSON payloads).

---

## HTTP API Reference

Base URL: **`http://127.0.0.1:47621`**

Both `/api/v1/<endpoint>` and short aliases `/<endpoint>` are accepted.

### 1. Check Status — `GET /api/v1/status` *(aliases: `/status`, `/health`)*

Returns server state, window visibility, opacity, click-through state, current revision, and line count.

```json
{
  "ok": true,
  "api_version": "1.0",
  "viewer": "Slipstream - Dog Edition",
  "port": 47621,
  "visible": true,
  "opacity": 0.75,
  "click_through": false,
  "title": "External Overlay",
  "font_size": "medium",
  "font_family": "",
  "font_path": "",
  "line_count": 3,
  "max_lines": 200,
  "revision": 4,
  "has_image": true,
  "image_width": 640,
  "image_height": 360,
  "image_fit": "contain",
  "image_position": "top",
  "image_alpha": 1.0
}
```

### 2. Read Current Lines — `GET /api/v1/messages` *(alias: `/messages`)*

Returns all currently displayed entries and their `id` values.

```json
{
  "ok": true,
  "revision": 4,
  "messages": [
    {
      "id": 1,
      "prefix": "[EN]",
      "text": "Hello everyone!",
      "color": "#FFFFFF",
      "prefix_color": "#66D9FF",
      "timestamp_ms": 1796417806123,
      "has_image": false,
      "image_width": 0,
      "image_height": 0
    }
  ]
}
```

### 3. Append Line(s) — `POST /api/v1/append` *(alias: `/append`)*

Appends one entry or a batch of lines to the bottom of the overlay (auto-scrolls when at the bottom, and trims oldest lines past `max_lines`).

**JSON fields (single entry):**
- `text` *(string, required)* — main message text.
- `prefix` *(string, optional)* — colored label prepended before `text` with a space (e.g. `"[JP→EN]"`, `"[Mic]"`).
- `color` *(string, optional)* — hex `#RRGGBB` or `#RRGGBBAA` for `text` (default `#FFFFFF`).
- `prefix_color` *(string, optional)* — hex `#RRGGBB` or `#RRGGBBAA` for `prefix` (default `#73D9FF`).
- `open` *(boolean, optional)* — if `true`, automatically opens the overlay window if it is currently closed.
- `image_base64` *(string, optional)* — Base64-encoded image bytes or `data:image/<type>;base64,...` data URI (PNG, JPEG, WebP, GIF, BMP, TGA) embedded inline below the line's text.
- `image_path` *(string, optional)* — local UTF-8 file path to an image on disk embedded inline below the line's text.
- `image_width`, `image_height` *(integer, optional, `16`–`1024`)* — override inline display width/height (preserves aspect ratio if only one is specified).

**Batch JSON fields:**
- `lines` *(array, optional)* — array of strings or entry objects `{ "text", "prefix"?, "color"?, "prefix_color"? }`.
- `open` *(boolean, optional)* — auto-open window if closed.

**Plain-text shortcut:** Sending `Content-Type: text/plain` (or a raw non-JSON body) appends the raw body text as a white line.

**Response:**
```json
{ "ok": true, "id": 12, "revision": 15, "line_count": 12 }
```

### 4. Replace All Text — `POST /api/v1/set` *(alias: `/set`)*

Clears existing lines and sets the overlay contents to the supplied entry / `lines` array / plain-text body. Ideal for static status panels or fixed-layout subtitle boxes. Supports `"open": true`.

### 5. Update an Entry In-Place — `POST /api/v1/update` *(alias: `/update`)*

Updates an existing line in place — ideal for **streaming / partial voice translation** before a sentence finishes.

- `id` *(integer, optional)* — entry ID returned by `/append`. If omitted, updates the **most recent** entry (or appends a new one if empty).
- `text`, `prefix`, `color`, `prefix_color` *(strings, optional)* — any provided field is updated.
- `image_base64`, `image_path`, `image_width`, `image_height` *(optional)* — attach or replace an inline image on that entry.
- `open` *(boolean, optional)* — auto-open window if closed.

### 6. Push or Clear a Dedicated Overlay Image — `POST /api/v1/image` & `DELETE /api/v1/image` *(aliases: `/image`)*

Supports **PNG**, **JPEG**, **WebP**, **GIF**, **BMP**, and **TGA** up to **8 MiB** in either JSON or raw binary mode:

**Option A — JSON payload (`Content-Type: application/json`):**
- `image_base64` *(string)* or `image_path` *(string)* — image source.
- `fit` *(string, optional)* — `"contain"` *(default, centered with aspect preserved)*, `"cover"` *(fills area, center-cropped)*, or `"stretch"`.
- `position` *(string, optional)* — `"top"` *(default: full window if no text, or top half above scrolling messages)*, `"background"` *(full window behind text)*, or `"only"` *(hides text log)*.
- `alpha` *(number, optional, `0.0`–`1.0`)* — image opacity (default `1.0`).
- `caption` *(string, optional)* — appends a caption line below the pinned image.
- `mode` *(string, optional)* — `"pinned"` *(default)* or `"append"` *(adds an inline image entry instead of replacing the pinned slot; accepts `width` / `height`)*.
- `open` *(boolean, optional)* — open the overlay window if closed.
- `clear` *(boolean, optional)* — set `true` to clear the pinned image.

**Option B — Raw binary upload (`Content-Type: image/png` / `image/jpeg` / `image/webp` / `application/octet-stream`):**
Send raw image bytes in the body and pass options as query parameters:
`POST /api/v1/image?fit=contain&position=top&alpha=0.95&open=true`

**Clear pinned image:** Send `DELETE /api/v1/image` or `POST /api/v1/image` with `{"clear": true}`.

**Response:**
```json
{
  "ok": true,
  "width": 640,
  "height": 360,
  "fit": "contain",
  "position": "top",
  "alpha": 1.0,
  "revision": 16
}
```

### 7. Clear Overlay — `POST /api/v1/clear` *(alias: `/clear`)*

Clears all entries **and** any pinned image.

### 8. List Available System Fonts — `GET /api/v1/fonts` *(alias: `/fonts`)*

Enumerates installed `.ttf`, `.otf`, and `.ttc` system fonts (plus Windows HKLM/HKCU font registry names), along with supported preset sizes and current overlay font settings.

- Optional query parameters:
  - `q` — case-insensitive substring filter on font `name` or `file` (e.g. `GET /api/v1/fonts?q=segoe`).
  - `refresh=1` — rescan system font folders if new fonts were installed while Slipstream was open.

```json
{
  "ok": true,
  "count": 214,
  "sizes": ["small", "medium", "large", "xlarge", "huge"],
  "size_presets": {
    "small": 11,
    "medium": 14,
    "large": 18,
    "xlarge": 24,
    "huge": 30
  },
  "current": {
    "font_size": "medium",
    "font_family": "",
    "font_path": ""
  },
  "fonts": [
    { "name": "Consolas", "file": "consola.ttf", "path": "C:/Windows/Fonts/consola.ttf" }
  ]
}
```

### 9. Configure Overlay — `POST /api/v1/config` *(alias: `/config`)*

Updates overlay settings dynamically (all fields optional):

```json
{
  "title": "Realtime Translate",
  "opacity": 0.45,
  "max_lines": 150,
  "visible": true,
  "click_through": false,
  "font_size": "xlarge",
  "font_family": "Segoe UI",
  "image_fit": "contain",
  "image_position": "top",
  "image_alpha": 1.0
}
```
- **`font_size`** — supports the 5 named presets matching standard subtitle UIs:
  - `"small"` (`11`), `"medium"` (`14`), `"large"` (`18`), `"xlarge"` / `"x-large"` (`24`), `"huge"` (`30`)
  - Presets with labels like `"X-Large (24)"` or `"Huge (30)"` are also accepted, as well as any custom size `6`–`72` (bare number / `"24px"`, or explicit points `"18pt"`).
- **`font_family`** *(alias: `"font"`)* — any installed system font family name returned by `GET /api/v1/fonts` (e.g. `"Segoe UI"`, `"Consolas"`, `"Arial"`, `"Meiryo"`). Pass `""` or `"default"` to revert to Slipstream's built-in font.
- **`font_path`** — optional explicit path to a `.ttf`, `.otf`, or `.ttc` file on disk (overrides `font_family`). Returns HTTP `400` if the requested font or file is not found.

**Font & Size Example (`curl`):**
```bash
curl -X POST http://127.0.0.1:47621/api/v1/config \
  -H "Content-Type: application/json" \
  -d "{\"font_family\":\"Segoe UI\",\"font_size\":\"xlarge\"}"
```

---

## Examples

### Python (Realtime Translator Pattern)
```python
import urllib.request
import json

BASE = "http://127.0.0.1:47621/api/v1"

def post(path, payload):
    req = urllib.request.Request(
        BASE + path,
        data=json.dumps(payload).encode("utf-8"),
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=2) as r:
        return json.loads(r.read().decode("utf-8"))

# Set window title and ensure it is open
post("/config", {"title": "Realtime Translate", "open": True, "visible": True})

# Start a streaming partial line
res = post("/append", {
    "prefix": "[Mika]",
    "prefix_color": "#73D9FF",
    "text": "Konnichi...",
    "color": "#CCCCCC",
    "open": True,
})
line_id = res["id"]

# Update that exact line once translation completes
post("/update", {
    "id": line_id,
    "text": "Hello everyone, good to see you!",
    "color": "#FFFFFF",
})
```

### curl
```bash
# Append styled text
curl -X POST http://127.0.0.1:47621/api/v1/append \
  -H "Content-Type: application/json" \
  -d "{\"prefix\":\"[TR]\",\"prefix_color\":\"#73D9FF\",\"text\":\"Hello from external app!\",\"open\":true}"

# Push a pinned PNG/JPEG/WebP/GIF directly as raw binary
curl -X POST "http://127.0.0.1:47621/api/v1/image?fit=contain&position=top&open=true" \
  -H "Content-Type: image/png" \
  --data-binary "@preview.png"

# Clear pinned image
curl -X DELETE http://127.0.0.1:47621/api/v1/image
```

### Node.js / JavaScript
```js
// Append inline image + text from local file
import fs from "node:fs";

await fetch("http://127.0.0.1:47621/api/v1/append", {
  method: "POST",
  headers: { "Content-Type": "application/json" },
  body: JSON.stringify({
    prefix: "[EN]",
    prefix_color: "#99FF99",
    text: "Subtitles + image connected!",
    image_base64: fs.readFileSync("badge.png").toString("base64"),
    image_width: 96,
    open: true,
  }),
});
```

### Python (Send Pinned / Inline Image)
```python
import base64, json, urllib.request

with open("chart.png", "rb") as f:
    b64 = base64.b64encode(f.read()).decode("ascii")

req = urllib.request.Request(
    "http://127.0.0.1:47621/api/v1/image",
    data=json.dumps({
        "image_base64": b64,
        "fit": "contain",
        "position": "top",
        "alpha": 0.95,
        "open": True,
    }).encode("utf-8"),
    headers={"Content-Type": "application/json"},
    method="POST",
)
urllib.request.urlopen(req, timeout=2)
```

### C# (.NET `HttpClient`)
```csharp
using var http = new HttpClient();
var payload = new StringContent(
    """{"prefix":"[App]","text":"Connected to Slipstream Overlay","open":true}""",
    System.Text.Encoding.UTF8,
    "application/json"
);
await http.PostAsync("http://127.0.0.1:47621/api/v1/append", payload);
```
