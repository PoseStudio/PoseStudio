# Privacy and Updates

PoseStudio makes two small network requests of its own, both optional, and sends an [error report](#error-reports) when something goes wrong — only once you have said it may. Nothing else ever leaves your computer. Your content, your poses and your settings are never uploaded.

The one download besides them is one you ask for: the model of the Render window's [AI Enhance](rendering.md#ai-enhance), fetched from Hugging Face (`huggingface.co`, and the file-storage servers it hands the download on to) when you click **Download** — the download window names each file and where it comes from first. Those servers see your computer's address and the files asked for, as any website does; nothing else is sent. AI Enhance itself runs entirely on your computer and sends nothing: not your scene, not your renders, not your prompts.

A few links in the application open a web page in your web browser — **Find Models on Civitai** and **Find LoRAs on Civitai** in the Render window, the Support window's links, the update prompt's download page. The browser fetches the page; PoseStudio itself sends nothing.

## The anonymous install ping

Two seconds after it starts, an official PoseStudio build sends one signed message to `posestudio.io` saying that this installation exists. It carries:

- a random **install ID** created the first time a ping is sent (a UUID: not derived from your machine, your account or anything else about you),
- the **application version**,
- the **operating system** name and version, and the **CPU architecture**,
- whether the application was **installed or is running portable**,
- the **Qt library version**,
- the **time** of the ping.

Nothing else — no names, no file names, no usage data, no location. The server counts distinct install IDs, which is how the project learns how many people use it and which versions are out there. There is no daily cap; every launch pings, and the server's counting keeps that honest.

Turn it off with **Edit → Preferences → General → Send an anonymous install ping**. The same page shows your install ID. A build compiled from source has no ping key and sends nothing regardless of the setting — the page says so.

## The update check

Three seconds after it starts, PoseStudio asks GitHub for the project's latest release — a plain request to the public releases API with nothing but the application's name and version as its user agent. When a newer version exists you get a message:

- **Open Download Page** opens the release in your browser.
- **Skip This Version** silences the startup message for that version; a still newer one will be offered again.
- **Later** asks again next launch.

The message does not block you; keep working and answer it when you like. Turn the startup check off with **Edit → Preferences → General → Check for updates at startup**.

**Help → Check for Updates…** runs the same check whenever you want and always reports — a newer release, *"You are running the latest release"*, or why the check failed. It ignores the skip setting. The answer can take a few seconds on a slow connection: the pointer shows the busy arrow meanwhile, PoseStudio stays usable, and choosing the entry again before the answer has come starts no second check.

Updating is manual: download the new installer or zip from the release page and run it. The installer upgrades in place and keeps your library and settings.

## Error reports

When something goes wrong, PoseStudio can tell its developers, so that the fault can be found and fixed. It asks first, once, and sends nothing until you have said yes.

**When a report is made.** A crash; an error PoseStudio itself notes as serious; something you asked for that failed — a file that would not import, a project that would not open or save, a render that failed; the application not answering for fifteen seconds or more; and a session that ended without being closed (PoseStudio was ended from outside, or the computer went down).

**Being asked.** The first time there is something to report, a message asks *Send Error Reports?* — after a crash, the next time PoseStudio starts.

- **Send Reports** sends what is waiting, and every later report without asking again.
- **Don't Send** discards what is waiting and sends nothing from then on.
- **Not Now** leaves the question for the next time.

**Show Details** in the message shows the report that is waiting, whole, before you decide. Change your mind at any time with **Edit → Preferences → General → Send error reports**; **Show an Example Report…** on that page shows a report as your computer would send it now.

**What a report carries:**

- **what went wrong**: the kind of problem, its message, and for a crash where in the program it happened (positions inside PoseStudio and the libraries it uses — never the contents of memory),
- **what PoseStudio was doing** at that moment (importing, rendering, saving), how long such things took in that session, and how smoothly the viewport was being drawn,
- **the application**: its version, installed or portable, the Qt library version, and whether the render engine and the AI Enhance helper are there,
- **the computer**: the operating system and its version, the processor's name and number of threads, the amount of memory, each screen's size, scaling and refresh rate, the graphics card with its driver version and memory, and the language and region the system is set to,
- **memory**: how much PoseStudio was using, and how much the computer had free,
- **the scene in numbers only**: how many figures, objects, lights, cameras and bones it held,
- **the last lines of PoseStudio's log** of that session,
- **the install ID** of the ping (above), so that several reports from one installation count as one, and the times of the problem and of the sending.

**What a report never carries.** No file or folder names: every path in a message and in the log's lines is replaced by `<path>`, with only the kind of file kept (`<path>.fbx`). Not your user name, your computer's name or an e-mail address — they are taken out the same way, and the server takes them out a second time before it stores anything. And nothing of your content: no figure, pose, texture, picture, prompt or project. A crash also leaves a memory snapshot in the log folder, for you to give to a developer if you choose to; it is never sent.

**How much is sent.** One report per problem per session, at most twelve in a session and forty in a day. A report that cannot be delivered waits on your computer and is tried again the next time PoseStudio runs, for two weeks at most.

**What happens to it.** Reports go to `posestudio.io` over an encrypted connection and are read by PoseStudio's developers to fix the program. Nothing else is done with them and they are not passed on. The server does not keep your computer's network address (only a scrambled form of it that changes every day, to stop floods of reports). Reports are deleted after 180 days. To have yours deleted sooner, write to `community@posestudio.org` with your install ID — it is on the General page of the Preferences.

A build compiled from source has no report key and sends nothing, whatever the setting — the General page says so.

## The log

PoseStudio writes a log of each session — what it did, its warnings and errors, and how long imports, renders and saves took — into a folder on your computer, and keeps the last ten. **Help → Open Log Folder** opens it, and so does the button on the General page of the Preferences. The newest file is the session that is running.

The logs stay on your computer. An error report takes the last lines of one, with the names taken out as described above. When you are asked for a log in a bug report, read it before you attach it: unlike a report, the file on your disk has your file and folder names in it. The times in a log are in UTC, not your local time. [Troubleshooting](troubleshooting.md#seeing-what-posestudio-is-doing) says how to read one.

## What's New after an update

The first time a new version starts, PoseStudio opens **What's New in PoseStudio x.y.z** as soon as you have clicked the splash screen away: the release notes of the version you are now running — what was added, changed and fixed — in a scrollable window of its own. When the release before it came out no more than a week earlier, its notes follow under *Also new in …*, so a version that comes out soon after a big one does not hide it. It appears once per version (a fresh install shows it too, for the version installed). **Release Notes** in the window opens the full history in this manual; **Close** (or `Enter` / `Esc`) puts it away.

**Help → What's New…** opens the same window whenever you like. To stop it opening by itself, untick **Show this window after an update** in the window, or **Edit → Preferences → General → Show What's New after an update**.

## Where your data is

| Data | Location | Uploaded? |
| --- | --- | --- |
| Settings, asset libraries, favorites | `%APPDATA%\PoseStudio\posestudio.db` | Never |
| Your content: HDR environments you add, materials you save | Wherever you keep them; `Documents\My PoseStudio Library` by default | Never |
| The stock content PoseStudio ships with | The `Built-In` folder in the application's own folder — nothing is copied into your Documents | Never |
| Poses, projects, rendered images | The `.pose` and `.pss` files and the images you save | Never |
| The install ID | In the settings database; shown on the General page | In the ping and in error reports, where each is enabled |
| The session logs, and a memory snapshot after a crash | `%LOCALAPPDATA%\PoseStudio\logs` (Help → Open Log Folder) | Never as files. An error report carries the last lines of a log, with file names and your name taken out — only if you agreed |
| Error reports waiting to be sent | `%LOCALAPPDATA%\PoseStudio\reports` | Only if you agreed |

Preferences → Factory Reset deletes the settings database, install ID included, and with it your answer about error reports: you are asked again the next time there is something to report. It leaves the logs; delete the log folder's files yourself whenever you like.
