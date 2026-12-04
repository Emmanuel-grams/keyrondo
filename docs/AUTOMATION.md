# The Automation side

Flows that work across programs: read a list in Excel, fill in Word, open a page, type into an old program, write a mail.
Back to the [overview](../README.md) · [the Gaming side](GAMING.md) · [the Assistance side](ASSISTANCE.md)

![A flow](flows.png)

Switch sides at the top left, with `Alt+1` (Gaming), `Alt+2` (Automation) and `Alt+3` (Assistance), or show only one of the first two
(*File › Customise… › Window › Sides*).

| Page | What it's for |
|---|---|
| **Flows** | build, check and run them |
| **Recipes** | 723 finished flows to start from |
| **Scripts** | AutoHotkey, PowerShell, Python, batch, VBScript and JavaScript |
| **Data** | global variables, passwords, work lists |
| **Runs** | what ran, how long each step took, what went wrong |
| **Text**, **Activity**, **Devices** | the same as on the Gaming side; *Devices* has what's connected and the checks of keyboard, mouse and controllers |

## The first five minutes

1. Open **Recipes**, choose *Invoices from a list*, leave *With sample files* ticked and press *Add it to my flows*.
2. Press `F5`. Below, the variables change as it goes; on the right of them stand its steps.
3. *Documents › Keyrondo samples › Invoices* has a Word document and a PDF for each row of the list, and all in one PDF.
4. Change the group *Settings* at the top of the flow to your own list and template. `{{Name}}` in a template is filled in
   from the column *Name*.

## Recipes

![Recipes](recipes.png)

Search or choose a kind, set it up on the right (folders, files, columns, times), and add it. Those with sample files can be tried at
once. 677 are small and to the point, [listed here](LIBRARY.md#automation-677): for texts and the clipboard, the workbook, document or presentation that's
open, files, PDFs, data, letters and lists, windows, the PC, the web, meetings, programming and creative programs. The other 46 are whole
jobs across several programs:

| | |
|---|---|
| **Office** | invoices from a list · one report from many workbooks · slides from workbooks · what changed between two lists · match the bank with the books · check supplier invoices against orders · Word files into PDFs · a contract from a form · tidy up a list · a new colleague |
| **Mail** (Outlook) | a report for every manager · file attachments by sender · payment reminders · sort support mails · morning briefing · orders from mails into Excel · remind of contracts that end |
| **Web** | watch prices · a web table into Excel · fill in a form for every row · sign in and download a report · watch my websites · pages into PDFs · data from a web service |
| **Files** | tidy Downloads · file documents by what's in them · back up and keep the last ten · duplicates · turn what arrives into PDF · rename with date and number |
| **This PC** | report on this PC · start my workspace · keep a service running · warn when a drive is full |
| **Clipboard** | a column into an SQL list · a path for code · cells into Markdown or HTML · tidy the selected text · the clipboard into a workbook |
| **Programs** | type a list into another program · a list out of a program · look up what's selected |
| **Scripts** | Python in the middle of a flow · PowerShell results as a table · AutoHotkey works, Keyrondo sums up · let other programs start a flow |

Those that send mails only show them, or put them into Drafts, until you choose otherwise.

## Actions

Keyrondo has more than 250 actions, about 170 of them made for this side. *Insert* (`Ctrl+I`) finds them by typing.

| Group | |
|---|---|
| **Excel** (29) | open, create, take over what's open · read and write cells, tables, formulas · add rows under the right columns · find, replace, sort, filter, format, colour by value, merge · sheets · charts (also as a picture), pivot tables · run macros · PDF, print, protect · put many workbooks together |
| **Word** (13), **PowerPoint** (8) | fill in templates, tables, pictures, bookmarks · read text and tables · save as docx, PDF and more · whole folders into PDFs · slides from data |
| **Outlook** (10), **mail server** | write, read, search, answer, forward, move, mark, save attachments · calendar, tasks, contacts · or without Outlook: send through any SMTP server; read, save attachments, move and mark on any IMAP server (Gmail, Yahoo, iCloud, GMX…; not Outlook.com, which needs a Microsoft sign-in) |
| **Browser** (18) | Edge or Chrome with a profile of its own · click, fill in, whole forms by their labels, upload, download, tables over several pages, lists, JavaScript, pictures and PDFs of pages · elements by their text, label or selector; *Pick* finds them |
| **Window elements** (11) | boxes, ticks, lists, menus, trees and tables of other programs, without moving the mouse · wait, read, take a picture of · *Pick an element…* points at them or shows the tree of a window |
| **Tables, lists, records** (21) | make, filter, sort, group, join, compare, compute columns, remove duplicates, tidy, turn · as CSV, HTML, Markdown, JSON |
| **Data files, PDF** (12) | CSV, JSON, XML, INI · text and tables out of PDFs, join them, take pages out |
| **Text, dates** (11) | find mail addresses, amounts, dates, anything by pattern · lines, templates, working days |
| **Files** (10 more) | find, rename many, copy or move many, wait for a file, duplicates, zip |
| **Scripts** (3) | run one in any language with the flow's variables, take its output and its variables back · saved scripts · ones that stay on |
| **Passwords** (3), **work lists** (5) | see below |
| **Dialogs** (4) | a form with several fields, files and folders, rows of a table, progress |
| **Databases** (3) | Access, SQL Server, ODBC, with values kept apart from the SQL |
| **System** (6 more) | services, registry, environment, programs, drives, printers, network |

Number and text fields take expressions, with more than 120 functions: `sum(data, 'Amount')`, `row.Name`,
`lookup(orders, 'Order', id, 'Amount', '')`, `dateadd(now(), 5, 'workdays')`, `money('€ 1.234,50')`,
`htmltable(data)`.

### When something fails

- **For each › If an item fails: go on with the next** keeps going, and what failed is a table in the end.
- **Try again if it fails**: so often, after so long, waiting longer each time.
- **Try / If it fails**, and *Fail with an error* for what you find yourself.
- **Flow › How it runs**: another flow that's run then, with the error; a time limit; a picture of the screen.
- **Work lists** are kept between runs: rows to do, done and failed. A flow that was stopped goes on where it left off, and
  the same row isn't put on twice.

### What starts a flow

A key, a time, working days, every other Thursday, the last working day of the month (made up for when the PC was off), a
file that arrives, a mail in Outlook or on a mail server, a program or window, the clipboard, unlocking the PC, another flow that has ended or
failed, or **a web address on this PC**: `http://127.0.0.1:48651/run/name?key=…` starts it, `&wait=1` gives its result back.
It only answers this PC, and only with the key.

## The check

![The check](check.png)

Every flow is looked over while you write it: mistakes in expressions, variables that were never set, blocks without an end,
files, scripts, passwords and programs that aren't there, passwords that stand in the flow, workbooks that aren't saved,
loops that nothing ends, mails that go out without asking. Click on one to get there.

*File › Write documentation…* makes a page about a flow: when it runs, what it does step by step, what it uses, and its last
runs. *File › Earlier versions…* goes back: while you work, a version is kept every few minutes.

## Scripts

![Scripts](scripts.png)

An editor with colours and line numbers, output below, and the line of an error marked. `Out` writes to the output and `Give`
hands a variable back to the flow, in every language. A script can **stay on** (AutoHotkey with hotkeys of its own), start
with Keyrondo, and ends with it, with the emergency stop, and while a blocked game runs. `.ahk`, `.ps1`, `.py`, `.cmd`, `.vbs`
and `.js` files can be dropped on the window; the language is recognised.

AutoHotkey and Python have to be installed on their own; the other languages come with Windows.

## Data

- **Passwords** are kept in the Windows Credential Manager, for your Windows user. Flows use them by name; the password is
  never in a flow, a file, the log or the variables. They can be typed, filled in on a page, or given to a script.
- **Variables** are shared by all flows and kept between runs: text, numbers, lists, records, tables.
- **Work lists**: look at them, do the failed ones again, remove what's done.

## Runs

![Runs](runs.png)

Every run with its result, its time and the steps it went through; what failed, at which action and, if you want it, a
picture of the screen then. Filter by flow and result, export as CSV. The last few thousand are kept, on this PC only.

## Good to know

- Office is driven through its own interface, in instances of its own that nobody sees and that are closed in the end.
  *Take over what's open* works in the workbook in front of you.
- The browser is Edge or Chrome with a **profile of its own** (`%LOCALAPPDATA%\Keyrondo\browser`): your everyday one isn't
  touched. Sign in once by hand; it stays signed in.
- The browser part is meant for your own accounts and data. Keep to the terms of a site.
- A flow from somewhere else can do anything you can. Keyrondo says what it could do and leaves it off until you've looked.
- `Esc` held for 15 seconds, or `Ctrl+Alt+Esc`, stops flows and scripts as well.
