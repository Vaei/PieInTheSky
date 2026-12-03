# Pie in the Sky

A looping video that matches the current weather, with the forecast and beach water quality drawn over it, on a Raspberry Pi 3 with a Pimoroni HyperPixel 4.0 Touch.

![The HUD over the default clip: the clock, current temperature and wind at top left with the next days below, the water-quality dot and SPF badge at top right with the UV index under them, and the hourly forecast down the right](docs/hud.png)

## Set the beach

Each Pi shows Orewa unless `/etc/pieinthesky/location.conf` names another beach. To change it, find the beach's slug and position at https://www.safeswim.org.nz/api/locations, then write them to the Pi:

```bash
ssh pieinthesky@pieinthesky.local 'printf "swim=stanmore-bay\nlatitude=-36.6240\nlongitude=174.7379\n" | sudo tee /etc/pieinthesky/location.conf && sudo systemctl restart pieinthesky'
```

The weather comes from the same latitude and longitude. `deploy/deploy.sh` doesn't change this file.

## Add weather clips

Each weather condition plays its own clip from `/opt/pieinthesky/clips/` on the Pi:

| File | Plays when the weather is |
|---|---|
| `clear.mp4` | Clear sky |
| `partly-cloudy.mp4` | Mainly clear or partly cloudy |
| `overcast.mp4` | Overcast |
| `fog.mp4` | Fog, including freezing fog |
| `rain.mp4` | Drizzle, rain, freezing rain and showers |
| `snow.mp4` | Snow, snow grains and snow showers |
| `storm.mp4` | Thunderstorm, including with hail |

For a different clip at night, add the same name with `-night`, for example `clear-night.mp4`. A missing night clip falls back to the day clip, and a missing day clip falls back to `/opt/pieinthesky/video.mp4`.

1. Convert your source video to the clip format:

   ```bash
   tools/encode_video.sh my-rain-footage.mp4 rain.mp4
   ```

2. Copy it to the Pi over SSH:

   ```bash
   scp rain.mp4 pieinthesky@pieinthesky.local:/tmp/
   ssh pieinthesky@pieinthesky.local 'sudo mv /tmp/rain.mp4 /opt/pieinthesky/clips/'
   ```

   Or put it in `build/clips/` and run `deploy/deploy.sh`, which copies every clip that changed.

The new clip starts at the next weather update (every 10 minutes), once the current clip finishes its loop. To start it now, run `ssh pieinthesky@pieinthesky.local 'sudo systemctl restart pieinthesky'`.

### Clip format

`tools/encode_video.sh` produces this from any source video, scaling and cropping to fill the screen:

| Setting | Value |
|---|---|
| Container | MP4 |
| Codec | H.264, High profile, level 4.0, no B-frames |
| Size | 800x480 |
| Frame rate | 30 fps |
| Pixel format | `yuv420p` |
| Audio | None |

The clip loops end to start forever, so its last frame should lead straight into its first.

## Change the Wi-Fi network

Add the new network while the Pi is still on the current one. It joins the new one automatically when that network is in range:

```bash
ssh pieinthesky@pieinthesky.local
sudo nmcli connection add type wifi ifname wlan0 con-name "NewNetworkName" ssid "NewNetworkName" wifi-sec.key-mgmt wpa-psk wifi-sec.psk "NewPassword"
```

If the Pi is already off the network, plug it into the router with an Ethernet cable and run the same commands. To edit or delete saved networks from a menu, run `sudo nmtui`.

## Update

```bash
ssh pieinthesky@pieinthesky.local pieinthesky-update
```

This builds the latest version from GitHub and restarts the display. Clips and `location.conf` stay as they are.

## Troubleshooting

Read the log first:

```bash
ssh pieinthesky@pieinthesky.local 'journalctl -u pieinthesky -n 30'
```

| Symptom | Fix |
|---|---|
| A clip never plays | The log line `playing <path>` names the clip in use. `cannot open` means the file is missing or not readable; check its name against the table above. |
| Screen stays black | `no connected DPI display` in the log means `dtoverlay=vc4-kms-dpi-hyperpixel4` is missing from `/boot/firmware/config.txt`. Add it and reboot. |
| Touch does nothing | `no Goodix touchscreen found` in the log means the touch controller did not start. Reboot; if it persists, reseat the screen on the GPIO header. |
| `pieinthesky.local` not found | The Pi is not on your network. See [Change the Wi-Fi network](#change-the-wi-fi-network). |
| Video freezes, or the Pi reboots by itself | The first freeze after each boot saves a report to `/var/lib/pieinthesky/stalls/`. Ten freezes within five minutes reboot the Pi. |
