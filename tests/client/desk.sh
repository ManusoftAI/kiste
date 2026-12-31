#!/bin/bash
# In the container: a screen, a sound card and a driver for the window. What is played into "voice" is said into the microphone.
set -e
mkdir -p "$HOME" "$XDG_RUNTIME_DIR" && chmod 700 "$XDG_RUNTIME_DIR"
printf 'pcm.!default { type pulse }\nctl.!default { type pulse }\n' > "$HOME/.asoundrc"
Xvfb "$DISPLAY" -screen 0 800x600x24 -nolisten tcp > /dev/null 2>&1 &
cat > "$HOME/sound.sh" <<'S'
pulseaudio -n --daemonize --exit-idle-time=-1 -L module-native-protocol-unix -L "module-null-sink sink_name=loud" -L "module-null-sink sink_name=voice" \
  -L "module-remap-source master=voice.monitor source_name=mic" > "$HOME/pulse.log" 2>&1
pactl set-default-sink loud
pactl set-default-source mic
S
bash "$HOME/sound.sh"
until xdpyinfo > /dev/null 2>&1; do sleep 0.05; done
exec dbus-run-session -- bash -c 'echo "$DBUS_SESSION_BUS_ADDRESS" > "$HOME/bus"; openbox > /dev/null 2>&1 & exec tauri-driver --port "$1" --native-port "$2"' _ "$1" "$2" > "$HOME/app.log" 2>&1
