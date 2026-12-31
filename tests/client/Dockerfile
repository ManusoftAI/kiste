# The app for the computer on Linux, to test it: with a screen, a microphone and a speaker that nobody sees or hears
FROM rust:1-slim-trixie
RUN apt-get update -qq && apt-get install -y -qq --no-install-recommends pkg-config g++ libasound2-dev libasound2-plugins libgtk-3-dev libwebkit2gtk-4.1-dev \
  libayatana-appindicator3-dev librsvg2-dev libxdo-dev webkit2gtk-driver xvfb xauth xdotool x11-utils openbox imagemagick libglib2.0-bin pulseaudio pulseaudio-utils \
  dbus-x11 python3 python3-numpy > /dev/null && rm -rf /var/lib/apt/lists/*
RUN rustup component add llvm-tools && cargo install --locked --root /opt/tools tauri-driver && rm -rf /usr/local/cargo/registry
ENV PATH=/opt/tools/bin:$PATH
