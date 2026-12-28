# License

Kiste, Copyright (C) 2026 Manuel Trunk (ManusoftAI)

This program is free software: you can redistribute it and/or modify it under the terms of the GNU Affero General Public
License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later
version. It is distributed without any warranty. The full text is in [LICENSE](LICENSE).

## Additional permission for the firmware

Under section 7 of the GNU Affero General Public License version 3 you may link or combine the firmware (`box/`) with the
libraries that Espressif Systems publishes for its chips under the "Espressif MIT" and "Espressif Modified MIT" licenses
(among them `esp_audio_codec`, `esp_codec_dev`, `esp_board_manager`, `esp_boards` and `esp_new_jpeg`), and convey the
result. Those libraries may only be used on Espressif products. Their own licenses keep applying to them, and you do not
have to provide their source code.

## Name, logo and pictures

The license above covers the program: code, texts, built-in designs and the icons of the user interface. It does not cover:

- the names "Kiste" and "ManusoftAI" as product names, and their logos (among them the start picture
  `box/firmware/main/assets/img_boot_kiste.png`)
- the pictures and the video in `docs/` (`banner.webp`, `designs.webp`, `kiste.webp`, `kiste.mp4`, `photos.webp`)

Copyright (C) 2026 Manuel Trunk (ManusoftAI), all rights reserved. You may pass them on unchanged as part of an unmodified
copy of this project, keep them in a fork you use to contribute, and show them when you write about Kiste. For your own
product or a changed version that you publish, use your own name, logo and pictures. You may say that it is based on Kiste.
No trademark rights are granted (section 7(e) of the license). Versions up to 0.1.1 were published without this section.

## Parts by others

- `box/firmware` started from Waveshare's factory firmware for the ESP32-S3-Touch-AMOLED-2.16, Copyright 2026 Waveshare,
  [Apache License 2.0](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.16), and has been changed a lot since.
  Files with their own license header keep that license.
- Fonts: Montserrat ([SIL Open Font License 1.1](client/desktop/ui/montserrat-LICENSE.txt)), DejaVu Sans Mono (Bitstream Vera license),
  Font Awesome 5 Free (icons in the font files and in the window of the app, SIL Open Font License 1.1),
  Inter in `docs/manual` ([SIL Open Font License 1.1](docs/manual/inter-LICENSE.txt)).
- Libraries, speech models and voices are downloaded when you build or install, and have their own licenses. Piper is GPL-3.0.
