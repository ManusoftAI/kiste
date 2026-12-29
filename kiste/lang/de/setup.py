"""German: what `kiste setup`, `kiste connect`, `kiste box`, `kiste app` and `kiste phone` ask and say in the terminal. {} stands for whatever is in there, in the same order.
What is missing stays English; tests/server/test_static.py looks after that."""

TEXTS = {
    # ---------------------------------------------------------------- kiste/terminal.py
    "Yes": "Ja", "No": "Nein", "Number": "Nummer", "ERROR:": "FEHLER:", "(arrow up to correct it)": "(Pfeil nach oben, um es zu verbessern)",
    "Take it anyway?": "Trotzdem nehmen?",
    # ---------------------------------------------------------------- kiste/setup.py
    "Which language do you speak with it?": "Welche Sprache sprichst du mit ihr?",
    "How should it call you?": "Wie soll sie dich nennen?",
    "Where is this computer?": "Wo steht dieser Computer?",
    "At home": "Zuhause", "At work": "Bei der Arbeit", "In a data centre": "Im Rechenzentrum", "Somewhere else": "Woanders",
    "the box then always says whom you are talking to": "die Kiste zeigt es dann immer an",
    "Looking who is there to answer": "Sehe nach, wer antworten kann",
    "Who answers?": "Wer antwortet?",
    "as it is now": "wie bisher",
    "Which voice?": "Welche Stimme?",
    "Natural (Pocket TTS)": "Natürlich (Pocket TTS)", "wants a computer with four cores": "braucht vier Prozessorkerne",
    "Small (Piper)": "Klein (Piper)", "also fast on a weak computer": "auch auf schwachen Computern schnell",
    "Start it together with the computer?": "Zusammen mit dem Computer starten?",
    "Keep the computer awake while it is plugged in? Asleep, it answers nobody":
        "Den Computer wach halten, solange er am Strom hängt? Im Schlaf antwortet er niemandem",
    "Keep the Mac awake while it is plugged in? Asleep, it answers nobody":
        "Den Mac wach halten, solange er am Strom hängt? Im Schlaf antwortet er niemandem",
    "Do you already have a Kiste, the box, and want to set it up now with a USB cable?":
        "Hast du schon eine Kiste, das Gerät, und möchtest sie jetzt mit einem USB-Kabel einrichten?",
    "Do you want to ask with an iPhone as well, without the box?": "Möchtest du auch mit einem iPhone fragen, ohne das Gerät?",
    "Do you want the app for this Mac as well, to talk and to dictate into any program?":
        "Möchtest du auch die App für diesen Mac, zum Sprechen und zum Diktieren in jedes Programm?",
    "Do you want the app for this computer as well, to talk and to dictate into any program?":
        "Möchtest du auch die App für diesen Computer, zum Sprechen und zum Diktieren in jedes Programm?",
    "May the box, your phone and other computers reach this one? Then please say yes when Windows asks right after this. It only opens the firewall "
    "for devices in your own network":
        "Dürfen die Kiste, dein Handy und andere Computer diesen hier erreichen? Dann sag bitte Ja, wenn Windows gleich danach fragt. Das öffnet die Firewall nur "
        "für Geräte in deinem eigenen Netz",
    "That did not work, so for now only this computer reaches the server. Try again with:  kiste connect":
        "Das hat nicht geklappt, der Server ist vorerst nur von diesem Computer aus erreichbar. Noch einmal versuchen:  kiste connect",
    "That was all.": "Das war alles.",
    "Now it loads up to 4 GB the first time, which takes a while.": "Beim ersten Mal lädt sie jetzt bis zu 4 GB, das dauert eine Weile.",
    "Voice": "Stimme", "Speech recognition": "Spracherkennung", "Starting": "Start", "Trying it out": "Probefrage", "App": "App",
    "The natural voice, up to 1.5 GB": "Die natürliche Stimme, bis zu 1,5 GB",
    "The natural voice does not work yet, so the small one speaks: {}\nTry again with:  kiste setup":
        "Die natürliche Stimme geht noch nicht, deshalb spricht die kleine: {}\nNoch einmal versuchen:  kiste setup",
    "Waiting for the server": "Warte auf den Server",
    "That did not work: {}\nWhat is wrong: kiste doctor": "Das hat nicht geklappt: {}\nWoran es liegt: kiste doctor",
    "Done": "Fertig", "this is Kiste {}": "das ist Kiste {}",
    "Ask here": "Hier fragen", "What time is it?": "Wie spät ist es?", "Something is wrong": "Etwas geht nicht", "Start it": "Starten",
    "Box, app or iPhone": "Kiste, App, iPhone",
    "If macOS asks whether Python may accept incoming connections: allow it, otherwise no other device reaches the server.":
        "Fragt macOS, ob Python eingehende Verbindungen annehmen darf: erlauben, sonst erreicht kein anderes Gerät den Server.",
    "The command kiste works in every new window, not in this one yet.": "Der Befehl kiste geht in jedem neuen Fenster, in diesem noch nicht.",
    "The server runs while you are logged in, and not while the computer sleeps.":
        "Der Server läuft, solange du angemeldet bist, und nicht, während der Computer schläft.",
    "The app is connected now. You can close this window.": "Die App ist jetzt verbunden. Dieses Fenster kannst du schließen.",
    "Please make room first: this needs 6 GB": "Mach bitte zuerst Platz: Es braucht 6 GB",
    "No language model found. Install one of these, or say where one is:\n{}":
        "Kein Sprachmodell gefunden. Installiere eines davon oder sag, wo eines ist:\n{}",
    "--brain {} does not exist, only: {}": "--brain {} gibt es nicht, nur: {}",
    "--program {} is not a program": "--program {} ist kein Programm",
    "--language en or de. How to add another one: docs/extend.md": "--language en oder de. Wie eine weitere dazukommt: docs/extend.md",
    "The download of Pocket TTS is damaged, please try again": "Pocket TTS kam beschädigt an, bitte versuch es noch einmal",
    "The server does not answer. What is wrong: kiste doctor": "Der Server antwortet nicht. Woran es liegt: kiste doctor",
    "Another Kiste server with another token is running on port {}: {}.\n"
    "Stop it ({} and the number in brackets), then run {} again. Your answers are saved":
        "An Port {} läuft ein anderer Server der Kiste mit einem anderen Token: {}.\n"
        "Beende ihn ({} und die Zahl in Klammern) und starte dann {} noch einmal. Deine Antworten sind gespeichert",
    "{}\nRun kiste setup again, it goes on where it stopped": "{}\nStarte kiste setup noch einmal, es geht dort weiter, wo es aufgehört hat",
    "{} failed. Run kiste setup again, it goes on where it stopped":
        "{} ist fehlgeschlagen. Starte kiste setup noch einmal, es geht dort weiter, wo es aufgehört hat",
    "Nobody answers. Without questions: --yes": "Niemand antwortet. Ohne Fragen: --yes",
    # ---------------------------------------------------------------- who answers
    "ready": "bereit", "found, you still have to log in": "gefunden, du musst dich noch anmelden",
    "gets installed now": "wird jetzt installiert", "gets installed now, {}": "wird jetzt installiert, {}",
    "needs an account with {}": "braucht ein Konto bei {}",
    "In which folder does it work? If you have notes or a second brain already, take that folder. If not, a new one is fine":
        "In welchem Ordner arbeitet es? Hast du schon Notizen oder ein Second Brain, nimm diesen Ordner. Wenn nicht, passt ein neuer",
    "May it change files in this folder? Without that it only reads": "Darf es Dateien in diesem Ordner ändern? Sonst liest es nur",
    "{} is a file, not a folder": "{} ist eine Datei, kein Ordner",
    "There is no {}, and you may not create it": "{} gibt es nicht, und du darfst es nicht anlegen",
    "You may not write in {}": "In {} darfst du nicht schreiben",
    "macOS protects {}: a program in the background may only read it with Full Disk Access, which is under Privacy & Security in the System Settings.":
        "macOS schützt {}: Ein Programm im Hintergrund darf dort nur mit Festplattenvollzugriff lesen, zu finden unter Datenschutz & Sicherheit in den "
        "Systemeinstellungen.",
    "That is everything you have. It could read and change all of it.": "Das ist alles, was du hast. Es könnte alles davon lesen und ändern.",
    "There is no {} yet, it would be new.": "{} gibt es noch nicht, der Ordner wäre neu.",
    "{} is missing: {}": "{} fehlt: {}",
    "{} is installed, but not in ~/.local/bin. Open a new terminal and run kiste setup again":
        "{} ist installiert, aber nicht in ~/.local/bin. Öffne ein neues Terminal und starte kiste setup noch einmal",
    "Not logged in yet. Do that before the first question: {}": "Noch nicht angemeldet. Mach das vor der ersten Frage: {}",
    "Log in to {}": "Bei {} anmelden",
    "{} on this computer": "{} auf diesem Computer",
    "{} or another address": "{} oder eine andere Adresse",
    "only talks, no files and no tools": "kann nur reden, sonst nichts",
    "Address of the interface": "Adresse der Schnittstelle",
    "It has to begin with http:// or https://": "Sie muss mit http:// oder https:// beginnen",
    "Nobody answers at {}.": "Unter {} antwortet niemand.",
    "Something answers at {}, but it does not know any models.": "Unter {} antwortet etwas, es kennt aber keine Modelle.",
    "Key (stays in .env, is not shown)": "Schlüssel (bleibt in .env, wird nicht angezeigt)",
    "It wants a key": "Hier braucht es einen Schlüssel",
    "The address does not accept this key.": "Die Adresse nimmt diesen Schlüssel nicht an.",
    "Which model?": "Welches Modell?",
    "A model is needed": "Es braucht ein Modell",
    "The address does not know {}, but {}.": "Die Adresse kennt {} nicht, aber {}.",
    "The address does not know {}.": "Die Adresse kennt {} nicht.",
    # ---------------------------------------------------------------- kiste/usb.py
    "Connect the box to this computer with a USB cable. If nothing happens: many cables can only charge. Or hold the\nleft key while you plug it in.":
        "Verbinde die Kiste per USB-Kabel mit diesem Computer. Passiert nichts: Viele Kabel können nur laden. Oder halte\ndie linke Taste, während du es einsteckst.",
    "Waiting for the box": "Warte auf die Kiste",
    "No box found on USB. Try again: kiste box": "Keine Kiste am USB gefunden. Noch einmal versuchen: kiste box",
    "You may not use {}. Run this and log in again:  sudo usermod -aG dialout $USER":
        "Du darfst {} nicht benutzen. Führe das aus und melde dich neu an:  sudo usermod -aG dialout $USER",
    "uv is missing. ./install.sh gets it, on Windows install.ps1": "uv fehlt. ./install.sh holt es, unter Windows install.ps1",
    "The download of the firmware is damaged, please try again": "Die Firmware kam beschädigt an, bitte versuch es noch einmal",
    "The firmware does not fit its description": "Die Firmware passt nicht zu ihrer Beschreibung",
    "There is no firmware to download. Build it, that needs Docker: box/build.sh": "Es gibt keine Firmware zum Laden. Selbst bauen geht mit Docker: box/build.sh",
    "{} is not complete. Nothing was erased. If you do not need it, delete it yourself":
        "{} ist nicht vollständig. Es wurde nichts gelöscht. Brauchst du die Datei nicht, lösch sie selbst",
    "There is a copy from before, it stays as it is: {}": "Es gibt schon eine Kopie, sie bleibt, wie sie ist: {}",
    "There is nothing stored on the box, or it could not be read. Nothing was erased. For a new box: kiste box":
        "Auf der Kiste ist nichts gespeichert, oder es ließ sich nicht lesen. Es wurde nichts gelöscht. Für eine neue Kiste: kiste box",
    "What was stored on the box is in {}": "Was auf der Kiste gespeichert war, liegt in {}",
    "Erased. The display stays dark or keeps its last picture until the firmware is on.":
        "Gelöscht. Das Display bleibt dunkel oder zeigt das letzte Bild, bis die Firmware drauf ist.",
    "There is no complete copy in {}": "In {} liegt keine vollständige Kopie",
    "Put back what was stored on the box before? What it knows now is lost.":
        "Zurückspielen, was vorher auf der Kiste gespeichert war? Was sie jetzt weiß, geht verloren.",
    "The box starts again. Does it know its Wi-Fi and servers? Then the copy, with your passwords in it, is deleted.":
        "Die Kiste startet neu. Kennt sie ihr WLAN und ihre Server? Dann wird die Kopie gelöscht, in der deine Passwörter stehen.",
    "The copy stays: {}": "Die Kopie bleibt: {}",
    "The box does not answer. On its display tap Settings, then Setup (with the pencil), leave that\npage open, and: kiste box --settings":
        "Die Kiste antwortet nicht. Tippe auf ihrem Display auf Einstellungen, dann Einrichten (mit dem Stift), lass die\nSeite offen, und: kiste box --settings",
    "The box knows {}. Add a Wi-Fi or change a password?": "Die Kiste kennt {}. Ein WLAN hinzufügen oder ein Passwort ändern?",
    "Which Wi-Fi? The box only sees networks with 2.4 GHz": "Welches WLAN? Die Kiste sieht nur Netze mit 2,4 GHz",
    "another one": "ein anderes", "Name of the Wi-Fi": "Name des WLANs",
    "Password of {} (goes to the box only)": "Passwort von {} (geht nur an die Kiste)",
    "The password needs 8 to 64 characters": "Das Passwort braucht 8 bis 64 Zeichen", "The name is missing or too long": "Der Name fehlt oder ist zu lang",
    "The box knows too many networks already": "Die Kiste kennt schon zu viele Netze", "The box could not save it": "Die Kiste konnte es nicht speichern",
    "The box says: {}": "Die Kiste sagt: {}",
    "No Kiste Server answers at {}. The address looks like http://ADDRESS:10041, `kiste connect` shows it there":
        "Unter {} antwortet kein Kiste Server. Die Adresse sieht aus wie http://ADRESSE:10041, `kiste connect` zeigt sie dort",
    "The server does not accept this token. It is in .env there, after KISTE_TOKEN=":
        "Der Server nimmt dieses Token nicht an. Es steht dort in .env hinter KISTE_TOKEN=",
    "Token of that server (goes to the box only)": "Token dieses Servers (geht nur an die Kiste)",
    "Where is that server?": "Wo steht dieser Server?",
    "The box did not accept it ({}: {})": "Die Kiste hat es nicht angenommen ({}: {})",
    "Kiste Server is not running on this computer, but it is needed now. Start it in another window:  kiste serve":
        "Der Kiste Server läuft auf diesem Computer nicht, wird jetzt aber gebraucht. Starte ihn in einem anderen Fenster:  kiste serve",
    "Waiting for Kiste Server": "Warte auf den Kiste Server",
    "It still does not run. What is wrong: kiste doctor. Then try again": "Er läuft immer noch nicht. Woran es liegt: kiste doctor. Dann noch einmal versuchen",
    "Firmware": "Firmware",
    "There is a device at {}. This erases everything on it, after a copy of its settings. Is that the box?":
        "An {} hängt ein Gerät. Alles darauf wird gelöscht, vorher werden die Einstellungen kopiert. Ist das die Kiste?",
    "There is a device at {}. This replaces the program on it, its settings stay. Is that the box?":
        "An {} hängt ein Gerät. Das Programm darauf wird ersetzt, die Einstellungen bleiben. Ist das die Kiste?",
    "Nothing was changed. If it is not the box: unplug it, connect the box, and start again":
        "Es wurde nichts geändert. Ist es nicht die Kiste: abziehen, die Kiste anschließen und neu beginnen",
    "Settings of the box": "Einstellungen der Kiste",
    "The box starts again now and opens its setup by itself.": "Die Kiste startet jetzt neu und öffnet das Einrichten von selbst.",
    "On the box: tap Settings, then Setup, the entry with the pencil. Leave that page open.":
        "Auf der Kiste: Tippe auf Einstellungen, dann Einrichten, den Eintrag mit dem Stift. Lass die Seite offen.",
    "The box knows this server now, as number {}. Tap Server on its start screen to choose it.":
        "Die Kiste kennt diesen Server jetzt, als Nummer {}. Tippe auf ihrem Startbildschirm auf Server, um ihn zu wählen.",
    "The box has everything.": "Die Kiste hat alles.",
    "It connects to {} now. Press its button and ask something.": "Sie verbindet sich jetzt mit {}. Drück die Taste und frag etwas.",
    "What was stored on it before comes back with: kiste box --restore": "Was vorher gespeichert war, kommt zurück mit: kiste box --restore",
    "Waiting until the box reports here": "Warte, bis sich die Kiste hier meldet",
    "It is connected, version {}.": "Sie ist verbunden, Version {}.",
    "Hello!": "Hallo!", "Press the button and ask me something.": "Drück die Taste und frag mich etwas.",
    'It answers everybody. Only you? Say to it: "{}"': "Sie antwortet allen. Nur dir? Sag zu ihr: „{}“",
    "It has not reported yet. Its display says why: is the password right, does the Wi-Fi have 2.4 GHz, does a firewall on this\n"
    "computer block the port? Change something: kiste box --settings":
        "Sie hat sich noch nicht gemeldet. Ihr Display sagt, warum: Stimmt das Passwort, hat das WLAN 2,4 GHz, sperrt eine Firewall auf\n"
        "diesem Computer den Port? Etwas ändern: kiste box --settings",
    "That did not work. Unplug the box, hold its left key while you plug it in again, then: kiste box":
        "Das hat nicht geklappt. Zieh die Kiste ab, halte beim Einstecken ihre linke Taste, dann: kiste box",
    "This asks questions, so it needs a terminal": "Das stellt Fragen und braucht deshalb ein Terminal",
    # ---------------------------------------------------------------- kiste/phone.py
    "iPhone": "iPhone",
    "These shortcuts are not signed yet, and only a Mac can do that. Run  kiste phone  on a Mac once and copy its folder data/phone here":
        "Diese Kurzbefehle sind noch nicht signiert, und das kann nur ein Mac. Starte  kiste phone  einmal auf einem Mac und kopiere dessen Ordner data/phone hierher",
    "Signing {}": "Signiere {}",
    "The Mac could not sign the shortcut. It needs the internet, and often an Apple account that is logged in.\n{}":
        "Der Mac konnte den Kurzbefehl nicht signieren. Das braucht Internet und oft einen angemeldeten Apple-Account.\n{}",
    "Point the camera of the iPhone at the code, in the same Wi-Fi. Or open this there:\n{}\n"
    "It holds your token, so only show it to people who may ask your server. The page explains every tap.":
        "Halte die Kamera des iPhones auf den Code, im selben WLAN. Oder öffne dort das hier:\n{}\n"
        "Darin steckt dein Token, zeig es also nur Leuten, die deinen Server fragen dürfen. Die Seite erklärt jeden Schritt.",
    "Waiting for a question. Ctrl-C ends this": "Warte auf eine Frage. Strg-C beendet das",
    "Your iPhone is set up.": "Dein iPhone ist eingerichtet.",
    "The question arrived, but: {}. What is wrong: kiste doctor": "Die Frage kam an, aber: {}. Woran es liegt: kiste doctor",
    # ---------------------------------------------------------------- kiste/connect.py
    "This server is not set up yet: kiste setup": "Dieser Server ist noch nicht eingerichtet: kiste setup",
    "What do you want to connect?": "Was möchtest du verbinden?",
    "The app on another computer": "Die App auf einem anderen Computer", "Mac or Windows": "Mac oder Windows",
    "The app on this computer": "Die App auf diesem Computer", "An iPhone": "Ein iPhone",
    "A box with a USB cable": "Eine Kiste mit USB-Kabel", "also puts the program on a new one": "bringt auch das Programm auf eine neue",
    "A box without a cable": "Eine Kiste ohne Kabel", "on its setup page": "auf ihrer Seite zum Einrichten",
    "1. Get the app there. On Windows load this and start it:": "1. Hol dort die App. Unter Windows das hier laden und starten:",
    "On a Mac, in the Terminal:": "Am Mac, im Terminal:",
    '2. In the app choose "I have one", or later Settings, Server, "Add a server", and paste this line as the connection:':
        "2. Wähle in der App „Habe schon einen“, oder später Einstellungen, Server, „Server hinzufügen“, und füge diese Zeile als Verbindung ein:",
    "On the box: tap Settings, then Setup, the entry with the pencil. Open that page on a phone or computer, add a server there,\n"
    "and paste this line as its address:":
        "Auf der Kiste: Tippe auf Einstellungen, dann Einrichten, den Eintrag mit dem Stift. Öffne die Seite am Handy oder Computer, füge dort\n"
        "einen Server hinzu, und setze diese Zeile als Adresse ein:",
    "If the server is not found by its name, take this one:": "Wird der Server unter seinem Namen nicht gefunden, nimm diese:",
    "It holds your token, so only give it to people who may ask your server.":
        "Darin steckt dein Token, gib sie also nur Leuten, die deinen Server fragen dürfen.",
    # ---------------------------------------------------------------- kiste/app.py
    "So far the app is only for the Mac and Windows. How it gets on such a computer and to this server:  kiste connect app":
        "Die App gibt es bisher nur für Mac und Windows. Wie sie auf so einen Computer und an diesen Server kommt:  kiste connect app",
    "There is no app to download. No internet, or this version has none yet": "Es gibt keine App zum Laden. Kein Internet, oder diese Version hat noch keine",
    "The app is up to date, it is in the start menu": "Die App ist aktuell, sie ist im Startmenü",
    "There is a newer app. Quit the one that is open through its symbol beside the clock, then: kiste app":
        "Es gibt eine neuere App. Beende die offene über ihr Symbol neben der Uhr, dann: kiste app",
    "Getting the app": "Hole die App", "The download broke off, please try again": "Das Laden brach ab, bitte versuch es noch einmal",
    "The download is damaged, please try again": "Die App kam beschädigt an, bitte versuch es noch einmal",
    "Hold Ctrl, Alt and K, and talk. With Ctrl, Alt and D it writes where the cursor is.":
        "Halte Strg, Alt und K und sprich. Mit Strg, Alt und D schreibt sie dort, wo der Cursor ist.",
    "Hold Control and Space, and talk. With Option and Space it writes where the cursor is.\n"
    "macOS asks for the microphone, and with the first dictation for Accessibility: allow both.":
        "Halte Control und Leertaste und sprich. Mit Option und Leertaste schreibt sie dort, wo der Cursor ist.\n"
        "macOS fragt nach dem Mikrofon und beim ersten Diktat nach den Bedienungshilfen: beides erlauben.",
}
