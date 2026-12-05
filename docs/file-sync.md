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
   to download leaves the existing copy untouched.
4. Shows one line per file ("Done" or "failed") and a summary.
5. On leaving the screen, disconnects and returns to Home.

Nothing runs in the background: the reader only connects when Sync is chosen.

## The list: `/sync.json`

```json
{
  "v": 1,
  "files": [
    { "url": "http://192.168.1.20:8137/digest.epub", "dest": "/Books/Daily Digest.epub" },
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

The file is at most 4 KB. Entries with another URL scheme, a relative path, a
path containing `..`, or a path to one of the reader's credential stores are
skipped. A downloaded book shows up in the Library like an uploaded one.

Because the list lives on the SD card, addresses of machines on your network
never need to be compiled into the firmware. Upload it like any other file:

```sh
curl -X POST -F "file=@sync.json" "http://<reader>/upload?path=%2F&overwrite=1"
```

## The server

Any HTTP server that answers a plain `GET` with the file and a
`Content-Length` works. Keep it read-only and limit it to the files the
reader needs. Give the computer a fixed address (a DHCP reservation in the
router), or rewrite and re-upload `sync.json` when its address changes.
