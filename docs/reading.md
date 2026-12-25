# Reading with ink

Tap the top fifth of the screen to open or close the menu. Choose **Library** to go home.
To reopen the most recent book when the Kobo starts, turn on **Settings > General > Resume on startup**.

## Add books

Choose **Settings > USB storage** and connect a trusted computer. Copy your books into an ordinary folder such as
`Books` on the Kobo. Eject safely and unplug. ink skips hidden folders and reserves `ink` for your settings and files.
The library can show up to 20,000 books. Large libraries take longer to scan the first time.

| File | How it reads |
|---|---|
| EPUB and KEPUB | Use DRM-free `.epub`, `.kepub` or `.kepub.epub` files. ink reflows them and uses their chapter headings, emphasis, links and pictures. |
| Plain text | Save as UTF-8 `.txt`, up to 16 MiB. |
| Markdown | Save as UTF-8 `.md` or `.markdown`, up to 16 MiB. ink understands simple headings, bullets, bold, italics and code. Complex formatting can appear as source text. |
| PDF | Read the original pages, including scans. Files that require a password cannot be opened. Chinese, Japanese and Korean text needs its fonts in the file, as almost every PDF has. |
| CBZ | Use a ZIP of page images. Number them in order, for example `001.jpg`, `002.jpg`. |

For **OPDS**, join a network under **Settings > Wi-Fi**. Open **Settings > Book sync**, enter the catalog address
and any required username and password, then choose **Sync now**. ink checks for EPUBs hourly while connected.
Use USB for the other formats.

## Organise the library

<table><tr>
<td width="33%"><img src="screens/library_list.png" alt="Three books in list view with reading progress"></td>
<td width="33%"><img src="screens/library_options.png" alt="Library view, reading status and history filters"></td>
<td width="33%"><img src="screens/details.png" alt="Book details with notes, favourite, status, collection and synopsis"></td>
</tr></table>

- Tap a book to read it. Hold it to see its size, format and available publisher, series, language and synopsis.
  **Notes & bookmarks** opens the book at its saved places, highlights and notes. **Delete book** asks before removing
  the file. Your notes stay.
- Tap **Favourite** to toggle the check mark. Tap **Status** to cycle through Automatic, Unread, Reading and Finished.
  Automatic marks a book finished at 98%. A manual choice stays until you change it.
- Choose **Collection** and type a name. Use the same name on other books to group them.
  Each book has one collection. Leave it blank to remove the book from that group. **Show collection** opens the group.
- Tap **View** or **Library options** in the footer to switch between covers and a list, filter by status or favourite,
  or browse **Collections** and **History**. History lists each opened book once, most recent first. **Clear filters** also clears your search.

## Read and find your place

Tap near the right edge to advance or the left edge to go back. You can also swipe. The directions reverse for
right-to-left books. Tap the bottom of the page to open **Go to**.

- Drag the slider to jump. **Back to page** returns you to where you jumped from. It disappears after a few page turns.
  Once you have reading history, the estimate uses your recent pace and the pages left in the chapter or book.
- Choose **Bookmark page** to save a place, or **Remove bookmark** to undo it. Open **Contents > Notes & bookmarks**
  to return to a saved place. **Search** finds text in the book.
- In an EPUB or KEPUB, tap an underlined internal link to follow a footnote. Hold a picture to enlarge it, drag to
  look around and tap to return to the text.
- Open the top menu to change the light and text size. **Text** has font, spacing, margins, weight, justification
  and hyphenation. For more fonts, copy `.ttf` or `.otf` files to `ink/fonts` over USB and choose **Text > Font**.

### PDF and CBZ

Tap the bottom edge for **Go to**. Tap the zoom control or hold the page to cycle through fit width, double size
and fit page. Drag a magnified page to pan. Tap the sides to turn pages. The direction button switches between left-to-right
and right-to-left paging for this book. Choose **Bookmarks** to see saved pages.

ink displays these pages as images. Text controls, search, word selection and book AI are unavailable.
The limit is 30,000 pages. Very large or complex pages can exceed the renderer's memory or time limits.

## Look up words and keep notes

Hold a word until it is selected, anywhere on the page. Drag before lifting your finger to extend the selection. The
word card shows an offline English definition when available. Choose **Highlight** or **Add note**. Hold a highlighted
word to edit or remove it.
For your own dictionary, put a UTF-8 file named `ink/dictionary.tsv` on the Kobo. Write one word and definition per
line with a tab between them. Your entries take precedence over the built-in WordNet definitions.

Open **Settings > Notes and highlights** to browse across books. You can copy the plain text files in `ink/notes`
to a computer. Editing those files changes the notes in ink. Each book's path, including the folder and extension,
identifies its notes and reading position. Moving or renaming a book gives it a new identity.
When upgrading, ink migrates an older notes file if it matches just one EPUB. If several books share the old name,
ink leaves that file in place for you to identify.

## Optional AI

[Set up your own key](../INSTALL.md#first-steps) and choose a provider under **Settings > AI**.
Open **Go to > AI** for a recap, a digest of at least three highlights or notes, or page translation.
The word card also offers language help. ink asks before sending book text. Enabling translation allows it to send more
text as you read. The provider bills your account. Only use text you have permission to share.

## Personalise and maintain the Kobo

- **Settings > General > Language** sets the interface language. Swipe the list for more.
- For a custom sleep image, copy `sleep.jpg` or `sleep.png` into `ink`. Use `off.jpg` or `off.png` for power off.
  Portrait pictures work best. Remove the files to restore the defaults.
- **Settings > General > About** shows storage and cache usage. **Clear cache** removes extracted text, images,
  covers, recaps and translations. Your books, notes and positions stay. Translating again can cost money.
- Connect power when you see the low-battery warning at 10%. At 2% or below, ink checks again after 30 seconds
  and attempts a safe shutdown if the battery is still critical and the device isn't charging.
