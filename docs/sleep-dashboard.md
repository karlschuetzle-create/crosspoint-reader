# Dashboard sleep screen

Set **Settings > Display > Sleep Screen** to **Dashboard** and the reader draws a
day-at-a-glance page when it goes to sleep: a header with the date, then three
sections ("Today", "Needs you", "Coming up") and a footer line.

The reader does not compute any of this. It lays out and draws the strings it
finds in a small JSON file on the SD card, so the content can come from any
calendar or to-do tool that can write that file.

## Data file

- Path on the SD card: `/dashboard.json`
- Encoding: UTF-8, at most 16 KB
- Upload it like any other file, for example with the File Transfer web API:

  ```sh
  curl -X POST -F "file=@dashboard.json" "http://<reader>/upload?path=%2F&overwrite=1"
  ```

If the file is missing, too large, not valid JSON, or has a different `v`, the
reader behaves exactly as with **Custom**: it shows `/sleep.bmp`, else a random
image from `/.sleep` or `/sleep`, else the default sleep screen.

## Format (version 1)

```json
{
  "v": 1,
  "day": "MONDAY",
  "date": "March 3",
  "badge": "12 open items",
  "today": [
    { "when": "9:30 AM", "text": "Team stand-up" },
    { "when": "All day", "text": "Library books due" }
  ],
  "needsTotal": 4,
  "needs": [
    { "title": "Renew passport", "meta": "Admin · due today · HIGH" },
    { "title": "Reply to landlord", "meta": "Home · overdue since Feb 28" }
  ],
  "upcoming": [
    { "when": "Tue 2:00p", "text": "Dentist" },
    { "when": "Fri", "text": "Trip to the coast" }
  ],
  "footer": "Updated Mon 7:05 AM · next due in 2 days"
}
```

| Key          | Type             | Use                                                                                  |
| ------------ | ---------------- | ------------------------------------------------------------------------------------ |
| `v`          | number           | Format version. Must be `1`.                                                         |
| `day`        | string           | Small line at the top of the header (weekday).                                       |
| `date`       | string           | Large header line.                                                                   |
| `badge`      | string           | Short text at the top right of the header.                                           |
| `today`      | array of objects | Rows of `when` (left column) and `text` (up to two lines). At most five are shown.   |
| `needs`      | array of objects | Items of `title` (bold, up to two lines) and `meta` (one line). As many as fit.      |
| `needsTotal` | number           | Real number of "needs you" items when `needs` lists only the first few. Optional.    |
| `upcoming`   | array of objects | Rows of `when` and `text` (one line each). At most three are shown, above the footer. |
| `footer`     | string           | One line in the bottom band.                                                         |

Every key except `v` is optional; a missing string draws nothing and a missing
array is an empty section. Rows that do not fit are counted in a "+ N more"
line. All text is drawn as given: format dates and times before writing the
file. The built-in UI fonts cover Latin and Latin Extended-A.

The section headings are fixed English text.

Under the badge the reader adds "Synced" and the time it last fetched its
files itself, once [Sync](file-sync.md#last-sync-time) has run. That line
comes from the reader, not from this file.
