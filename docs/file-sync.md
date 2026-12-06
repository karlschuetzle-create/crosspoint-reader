# Sync (File Transfer menu)

**Home > File Transfer > Sync** downloads a fixed list of files from a server
on your network to the SD card. It is meant for content that is rebuilt
regularly on a computer, such as a daily EPUB and the
[dashboard](sleep-dashboard.md) data file, so the reader can fetch the new
copies itself instead of waiting for an upload.

What it does, in order:

1. Reads the list from `/sync.json` on the SD card.
2. Joins Wi-Fi through the normal Wi-Fi screen, which connects to a saved
   network on its own.
3. Downloads each file and replaces the copy on the card. A file that fails
   to download leaves the existing copy untouched. When a book's content
   changed, its cached layout and reading position are cleared so the new
   edition opens at the start; fetching an identical file keeps your place.
4. Shows one line per file ("Done" or "failed") and a summary.
5. On leaving the screen, disconnects and returns to Home.

Unless [scheduled sync](#scheduled-sync) is turned on, nothing runs in the
background: the reader only connects when Sync is chosen.

## The list: `/sync.json`

```json
{
  "v": 1,
  "files": [
    { "url": "http://192.168.1.20:8137/digest.epub", "dest": "/Books/Daily Digest.epub", "home": "Daily Digest" },
    { "url": "http://192.168.1.20:8137/dashboard.json", "dest": "/dashboard.json" }
  ]
}
```

| Key            | Use                                                                                    |
| -------------- | -------------------------------------------------------------------------------------- |
| `v`            | Format version. Must be `1`.                                                           |
| `files`        | Up to eight entries, fetched in order.                                                 |
| `files[].url`  | `http://` or `https://` address of the file. Plain http is fine for a local server.     |
| `files[].dest` | Absolute path on the SD card to write. Missing folders are created.                    |
| `files[].home` | Optional. Shows this book as a shortcut on the home screen under the given name.       |

The file is at most 4 KB. Entries with another URL scheme, a relative path, a
path containing `..`, or a path to one of the reader's credential stores are
skipped. A downloaded book shows up in the Library like an uploaded one.

Because the list lives on the SD card, addresses of machines on your network
never need to be compiled into the firmware. Upload it like any other file:

```sh
curl -X POST -F "file=@sync.json" "http://<reader>/upload?path=%2F&overwrite=1"
```

## Home screen shortcut

The first entry with a `home` label whose `dest` is a book on the card gets a
row of its own at the top of the home menu, under that name (up to 28 bytes).
Selecting it opens the book directly. The row appears on the list-style home
screens (Classic, Lyra, Lyra 3 Covers, RoundedRaff) when the menu has room for
one more row; the Cover Grid home has a fixed tab bar and does not show it.

## Last sync time

After a sync in which every file arrived, the reader notes the time. The
[Dashboard sleep screen](sleep-dashboard.md) shows it at the top right as
"Synced Sat 4:08 PM", in the reader's time zone and clock format (Settings >
Clock). Nothing is noted while the reader's clock has never been set.

## Scheduled sync

**Settings > System > Scheduled Sync** (X4 Pro only, off by default) makes the
reader fetch the same list by itself while it is asleep: every hour, every 3,
6 or 12 hours, or once a day.

When the reader goes to sleep it arms a timer next to the power button. When
the timer fires, the reader:

1. Starts without the screen, the light or Bluetooth.
2. Joins the Wi-Fi network it used last (10 second limit).
3. Checks that the server answers (3 second limit), then downloads the list.
4. If the sleep screen is set to Dashboard, repaints it when every file
   arrived (so the "Synced" time advances) or `/dashboard.json` changed.
   After a failed attempt the screen is not touched, so a "Synced" time that
   has stopped advancing means the reader could not reach the server.
5. Goes back to sleep and arms the timer again.

Good to know:

- The interval is measured from the last scheduled sync, not from the moment
  the reader went to sleep, so reading every day does not postpone it. A sync
  that came due while the reader was in use runs a minute after it next goes
  to sleep.
- It never runs while the reader is awake. Use File Transfer > Sync for that.
- A failed attempt (network out of range, computer off) is not retried until
  the next interval.
- Below 20% battery the timer is not armed. It resumes with the first sleep
  after charging.
- After the battery has run flat or the reader was reset with the pin, the
  schedule starts over at the next sleep.
- The power button is ignored for the few seconds a sync takes. If it is
  still held when the sync ends, the reader starts up normally.
- With Quick Resume as the sleep screen, files are still fetched but the
  screen is left alone.

Battery: each wake keeps the processor and the Wi-Fi radio on for roughly 5 to
15 seconds, and a Dashboard repaint adds one screen refresh per successful
sync. These are estimates from
the code path, not measurements. Shorter intervals cost proportionally more;
the cheapest setting that is fresh enough is the right one.

## The server

Any HTTP server that answers a plain `GET` with the file and a
`Content-Length` works. Keep it read-only and limit it to the files the
reader needs. Give the computer a fixed address (a DHCP reservation in the
router), or rewrite and re-upload `sync.json` when its address changes.
