#!/usr/bin/env python3
"""On-device tests for music from the microSD card, over the board's HTTP API.

    python3 tools/test_card.py http://192.168.1.14 [test ...] [--manual] [--expect N]
    python3 tools/test_card.py http://192.168.1.14 --soak HOURS

With no test names every non-manual test runs, in order. --manual adds the tests that need a hand on the board
(pulling the card, a power cycle). --expect N: the card holds exactly N playable tracks.

--soak HOURS plays the card in a loop for that long and checks it every 30 s: it fails on a restart, a track that
will not play, a track that does not end (its length + 30 s), or less than 30 000 bytes of free heap.

The tests that need a broken or missing folder, or the card unmounted under the player, use sd commands that only a
build with -DPHOSPHOR_TEST_COMMANDS has (add it to DEFINES in build.sh); without them they print SKIP.

A test whose files are not on the card prints SKIP: any card with a few MP3s runs most of them (an MP3 encoded
with LAME or another encoder that writes a Xing/Info header lets the tests start near a track's end). The full fixture card (FAT32):
    /music/01 short.mp3        CBR, ~20 s, ID3v2.3 title "Short One", artist "Tester"
    /music/02 vbr.mp3          VBR with a Xing header, ~20 s
    /music/Ölü Şarkı.mp3       ~20 s, LAME-encoded (has an Info header)
    /music/sub/deep/03 nested.mp3
    /music/04 tune.m4a
    /music/skip.flac           must not be listed
    /empty/                    an empty folder
    /bad/x1.mp3 .. x6.mp3      zero bytes or random bytes
"""

import http.client
import json
import sys
import time
from urllib.parse import urlencode, urlsplit


class Device:
    def __init__(self, url):
        parsed = urlsplit(url)
        if parsed.scheme != "http" or not parsed.hostname or parsed.path not in ("", "/"):
            raise ValueError("use a device URL such as http://192.168.1.14")
        self.host, self.port = parsed.hostname, parsed.port or 80

    def request(self, method, path, body=None, headers=None, timeout=10):
        client = http.client.HTTPConnection(self.host, self.port, timeout=timeout)
        try:
            client.request(method, path, body=body, headers=headers or {})
            response = client.getresponse()
            return response.status, response.read()
        finally:
            client.close()

    def cmd(self, name, arg=""):
        body = urlencode({"name": name, "arg": arg})
        code, data = self.request("POST", "/cmd", body, {
            "X-Phosphor": "1", "Content-Type": "application/x-www-form-urlencoded"})
        if code != 200:
            raise RuntimeError(f"/cmd {name} {arg}: HTTP {code} {data.decode(errors='replace').strip()}")
        text = data.decode()
        try:
            return json.loads(text)
        except ValueError:
            return {"reply": text.strip()}

    def test_cmd(self, arg):
        """The sd commands only a build with -DPHOSPHOR_TEST_COMMANDS has (root:<folder>, unroot, yank)."""
        r = self.cmd("sd", arg)
        if "error" in r:
            raise Skip(f"sd {arg} needs a build with -DPHOSPHOR_TEST_COMMANDS")
        return r

    def state(self):
        return self.cmd("state")

    def wait_for(self, pred, seconds, every=0.5):
        """Polls the state until pred(state) is true; returns the last state and whether it matched."""
        end = time.time() + seconds
        s = self.state()
        while not pred(s):
            if time.time() > end:
                return s, False
            time.sleep(every)
            s = self.state()
        return s, True


class Skip(Exception):
    pass


def check(cond, detail):
    if not cond:
        raise AssertionError(detail)


# ---------------------------------------------------------------------------------------------------------------------

def rescan_counts(d, opts):
    d.cmd("sd", "rescan")
    s, ok = d.wait_for(lambda s: s.get("card") in ("ready", "empty", "nocard"), 30)
    check(ok, f"card still {s.get('card')!r} after 30 s")
    check(s["card"] == "ready", f"card {s['card']!r}, track_count {s.get('track_count')}")
    if opts.get("expect") is not None:
        check(s["track_count"] == opts["expect"], f"track_count {s['track_count']}, expected {opts['expect']}")
    else:
        check(s["track_count"] > 0, "no tracks")
    print(f"  {s['track_count']} tracks")


def radio_still_plays(d, opts):
    d.cmd("radio", "3")
    s, ok = d.wait_for(lambda s: s.get("radio") == "playing", 15)
    check(ok, f"radio {s.get('radio')!r} after 15 s")
    d.cmd("radio", "stop")
    s, ok = d.wait_for(lambda s: s.get("radio") == "off", 5)
    check(ok, f"radio {s.get('radio')!r} after stop")


def heap(d):
    code, body = d.request("GET", "/status")
    return json.loads(body).get("heap_free")


def need_tracks(d, n=1):
    s = d.state()
    if s.get("card") != "ready":
        d.cmd("sd", "rescan")
        s, _ = d.wait_for(lambda s: s.get("card") in ("ready", "empty", "nocard"), 30)
    if s.get("card") != "ready" or s.get("track_count", 0) < n:
        raise Skip(f"needs {n} tracks, card {s.get('card')!r} with {s.get('track_count')}")
    return s["track_count"]


def all_tracks(d):
    tracks, start = [], 0
    while True:
        page = d.cmd("sdlist", f"{start},50")
        check(page.get("from") == start, f"sdlist from {page.get('from')}, asked {start}")
        tracks += page["tracks"]
        if len(page["tracks"]) < 50:
            return tracks
        start += 50


def play_card(d, arg, seconds=10):
    d.cmd("sd", arg)
    s, ok = d.wait_for(lambda s: s.get("radio") == "playing" and s.get("source") == "card", seconds)
    check(ok, f"sd {arg}: radio {s.get('radio')!r}, source {s.get('source')!r} after {seconds} s")
    return s


def plays_first(d, opts):
    need_tracks(d)
    before = heap(d)
    s = play_card(d, "0")
    check(s["track"] == 0, f"track {s['track']}")
    check(s["track_title"], "no track title")
    time.sleep(5)
    print(f"  {s['track_title']!r} by {s['track_artist']!r}; heap_free {before} idle, {heap(d)} playing")


def advances_at_eof(d, opts):
    need_tracks(d, 2)
    play_card(d, "0")
    s, ok = d.wait_for(lambda s: s.get("duration_s", 0) > 0, 10)
    if not ok:
        raise Skip("track 0 reports no duration")
    if s["duration_s"] > 10:
        play_card(d, f"0@{s['duration_s'] - 6}")
    s, ok = d.wait_for(lambda s: s.get("track") == 1 and s.get("radio") == "playing", 40)
    check(ok, f"track {s.get('track')}, radio {s.get('radio')!r}, position {s.get('position_s')}")


def pause_holds(d, opts):
    need_tracks(d)
    play_card(d, "0")
    time.sleep(3)
    d.cmd("sd", "pause")
    s, ok = d.wait_for(lambda s: s.get("radio") == "paused", 3)
    check(ok, f"radio {s.get('radio')!r} after pause")
    pos = s["position_s"]
    time.sleep(15)
    s = d.state()
    check(s["radio"] == "paused", f"radio {s['radio']!r} 15 s into the pause")
    check(abs(s["position_s"] - pos) <= 1, f"position moved {pos} -> {s['position_s']} while paused")
    d.cmd("sd", "pause")
    s, ok = d.wait_for(lambda s: s.get("radio") == "playing", 5)
    check(ok, f"radio {s.get('radio')!r} after resume")
    s, ok = d.wait_for(lambda s: s.get("position_s", 0) >= pos + 2, 6)
    check(ok, f"position {s.get('position_s')} did not grow from {pos}")


def sound_moves(d, what):
    s, ok = d.wait_for(lambda s: s.get("radio") == "playing" and s.get("duration_s", 0) > 0
                       and s.get("position_s", 0) >= 3, 15)
    check(ok, f"{what}: radio {s.get('radio')!r}, track {s.get('track')}, position {s.get('position_s')}, "
              f"duration {s.get('duration_s')}")


def stop_while_paused(d, opts):
    # the library's stopSong() leaves a paused file open: a remount after it broke every read
    need_tracks(d, 2)
    play_card(d, "0")
    time.sleep(3)
    d.cmd("sd", "pause")
    d.wait_for(lambda s: s.get("radio") == "paused", 3)
    d.cmd("sd", "stop")
    d.wait_for(lambda s: s.get("radio") == "off", 3)
    d.cmd("sd", "rescan")
    d.wait_for(lambda s: s.get("card") == "ready", 30)
    d.cmd("sd", "1")
    sound_moves(d, "after stop while paused and a rescan")


def next_while_paused(d, opts):
    # each skip from a paused track used to leave a file open; the card allows 5
    n = need_tracks(d, 2)
    play_card(d, "0")
    for i in range(7):
        time.sleep(2)
        d.cmd("sd", "pause")
        d.wait_for(lambda s: s.get("radio") == "paused", 3)
        d.cmd("sd", "next")
        d.wait_for(lambda s, t=(i + 1) % n: s.get("track") == t, 5)
    sound_moves(d, "after 7 skips from a pause")


def next_prev_wrap(d, opts):
    n = need_tracks(d, 2)
    play_card(d, "0")
    d.cmd("sd", "prev")
    s, ok = d.wait_for(lambda s: s.get("track") == n - 1 and s.get("radio") == "playing", 10)
    check(ok, f"prev from 0: track {s.get('track')}, expected {n - 1}")
    d.cmd("sd", "next")
    s, ok = d.wait_for(lambda s: s.get("track") == 0 and s.get("radio") == "playing", 10)
    check(ok, f"next from last: track {s.get('track')}")


def shuffle_keeps_track(d, opts):
    n = need_tracks(d, 3)
    s = play_card(d, str(min(3, n - 1)))
    title = s["track_title"]
    d.cmd("sd", "shuffle")
    s, ok = d.wait_for(lambda s: s.get("shuffle") is True, 5)
    check(ok, "shuffle not on")
    check(s["track_title"] == title, f"track changed: {title!r} -> {s['track_title']!r}")
    check(s["radio"] == "playing", f"radio {s['radio']!r} after shuffle")
    tracks = all_tracks(d)
    paths = [t["path"] for t in tracks]
    check(len(paths) == n and len(set(paths)) == n, f"sdlist gave {len(paths)} paths, {len(set(paths))} distinct, of {n}")
    check([t["i"] for t in tracks] == list(range(n)), "sdlist indices are not 0..n-1")
    check(not [p for p in paths if p.lower().endswith(".flac")], "a .flac file is listed")
    d.cmd("sd", "unshuffle")
    s, ok = d.wait_for(lambda s: s.get("shuffle") is False, 5)
    check(ok and s["track_title"] == title, "unshuffle changed the track or did not turn off")


def m4a_after_stream(d, opts):
    need_tracks(d)
    m4a = [t["i"] for t in all_tracks(d) if t["path"].lower().endswith(".m4a")]
    if not m4a:
        raise Skip("no .m4a on the card")
    d.cmd("radio", "3")
    s, ok = d.wait_for(lambda s: s.get("radio") == "playing", 15)
    check(ok, "the station did not play")
    play_card(d, str(m4a[0]))


def play_after_boot(d, opts):
    input("  power-cycle the board, wait for the clock, then press Enter ")
    play_card(d, "0", 20)


def app_resumes_card(d, opts):
    need_tracks(d, 3)
    play_card(d, "2")
    time.sleep(8)
    d.cmd("app", "blackjack")
    s, ok = d.wait_for(lambda s: s.get("radio") in ("off", "paused"), 5)
    check(ok, f"radio {s.get('radio')!r} with the app open")
    time.sleep(2)
    d.cmd("app", "close")
    s, ok = d.wait_for(lambda s: s.get("radio") == "playing" and s.get("source") == "card", 10)
    check(ok, f"after the app: radio {s.get('radio')!r}, source {s.get('source')!r}")
    check(s["track"] == 2, f"track {s['track']}")
    check(s["position_s"] >= 6, f"position {s['position_s']}: started over")


def all_bad_files(d, opts):
    d.test_cmd("root:/bad")
    s, _ = d.wait_for(lambda s: s.get("card") in ("ready", "empty", "nocard"), 30)
    try:
        if s.get("card") != "ready":
            raise Skip("no /bad folder of broken MP3s on the card")
        d.cmd("sd", "play")
        s, ok = d.wait_for(lambda s: s.get("radio") == "failed", 60, every=1)
        check(ok, f"radio {s.get('radio')!r}, track {s.get('track')} after 60 s")
        track = s["track"]
        time.sleep(5)
        check(d.state()["track"] == track, "still skipping after failed")
    finally:
        d.cmd("sd", "stop")
        d.cmd("sd", "rescan")
        d.wait_for(lambda s: s.get("card") != "unknown", 30)


def card_pulled(d, opts):
    need_tracks(d)
    play_card(d, "0")
    input("  pull the card out now, then press Enter ")
    s, ok = d.wait_for(lambda s: s.get("card") == "nocard" and s.get("radio") == "off", 15)
    check(ok, f"card {s.get('card')!r}, radio {s.get('radio')!r}")
    input("  put the card back, then press Enter ")
    d.cmd("sd", "rescan")


def page(d, name):
    code, body = d.request("POST", "/page", urlencode({"name": name}), {
        "X-Phosphor": "1", "Content-Type": "application/x-www-form-urlencoded"})
    check(code == 200, f"/page {name}: HTTP {code} {body.decode(errors='replace').strip()}")
    time.sleep(0.5)
    code, body = d.request("GET", "/status")
    return json.loads(body)["mode"]


def tap(d, x, y, kind="tap"):
    d.cmd("touch", f"{kind},{x},{y}")
    time.sleep(0.3)


def page_exists(d, opts):
    check(page(d, "music") == "music", "/status mode is not music")


def page_tap_keys(d, opts):
    need_tracks(d, 2)
    d.cmd("sd", "stop")
    page(d, "music")
    tap(d, 145, 150)  # PLAY key: keys sit at x 16+87i .. 99+87i, y 136..164
    s, ok = d.wait_for(lambda s: s.get("radio") == "playing" and s.get("source") == "card", 15)
    check(ok, f"PLAY key: radio {s.get('radio')!r}, source {s.get('source')!r}")
    track = s["track"]
    tap(d, 232, 150)  # NEXT
    n = s["track_count"]
    s, ok = d.wait_for(lambda s: s.get("track") == (track + 1) % n and s.get("radio") == "playing", 10)
    check(ok, f"NEXT key: track {s.get('track')}, expected {(track + 1) % n}")
    was = s["shuffle"]
    tap(d, 319, 150)  # SHUF
    s, ok = d.wait_for(lambda s: s.get("shuffle") == (not was), 5)
    check(ok, "SHUF key did not toggle shuffle")
    tap(d, 319, 150)
    tap(d, 100, 60)  # anywhere above the keys: pause
    s, ok = d.wait_for(lambda s: s.get("radio") == "paused", 5)
    check(ok, f"tap: radio {s.get('radio')!r}, expected paused")
    d.cmd("sd", "stop")


def page_hold_rescans(d, opts):
    n = need_tracks(d)
    page(d, "music")
    tap(d, 100, 60, "hold")
    s, ok = d.wait_for(lambda s: s.get("card") == "ready", 30)
    check(ok, f"card {s.get('card')!r} after the hold")
    check(s["track_count"] == n, f"track_count {s['track_count']}, was {n}")


def settings_lists_music(d, opts):
    code, body = d.request("GET", "/settings")
    check(code == 200 and b"'music'" in body, "the web settings page has no 'music' page")


def old_page_names(d, opts):
    for name in ("radio", "weather", "settings", "clock"):
        check(page(d, name) == name, f"/page {name} shows another page")


def remembers_track(d, opts):
    n = need_tracks(d, 6)
    play_card(d, "5")
    time.sleep(4)  # the playing track is saved every 2 s
    d.cmd("sd", "stop")
    input("  restart the board (RESET or power), wait for the clock, then press Enter ")
    page(d, "music")
    tap(d, 145, 150)  # PLAY
    s, ok = d.wait_for(lambda s: s.get("radio") == "playing" and s.get("source") == "card", 20)
    check(ok, f"radio {s.get('radio')!r} after PLAY")
    check(s["track"] == 5, f"started at track {s['track']}, expected 5 of {n}")


def settings_post(d, body):
    code, data = d.request("POST", "/api/settings", body, {"X-Phosphor": "1", "Content-Type": "text/plain"})
    check(code == 200, f"/api/settings {body.strip()!r}: HTTP {code} {data.decode(errors='replace').strip()}")


def settings_text(d):
    code, data = d.request("GET", "/api/settings")
    return data.decode()


def alarm_reset(d):
    d.cmd("alarm", "stop")
    settings_post(d, "alarm_sound=radio\n")


def setting_roundtrip(d, opts):
    try:
        settings_post(d, "alarm_sound=card\n")
        check("alarm_sound=card" in settings_text(d).splitlines(), "no line alarm_sound=card in the settings")
        check(d.state().get("alarm_sound") == "card", f"state alarm_sound {d.state().get('alarm_sound')!r}")
        settings_post(d, "alarm_sound=bogus\n")
        check("alarm_sound=radio" in settings_text(d).splitlines(), "an unknown value did not read back as radio")
    finally:
        alarm_reset(d)


def alarm_plays_card(d, opts):
    need_tracks(d, 2)
    vol = d.state()["volume"]
    try:
        settings_post(d, "alarm_sound=card\n")
        play_card(d, "1")
        d.cmd("sd", "stop")
        d.wait_for(lambda s: s.get("radio") == "off", 5)
        d.cmd("alarm", "ring")
        s, ok = d.wait_for(lambda s: s.get("radio") == "playing" and s.get("source") == "card", 15)
        check(ok, f"alarm: radio {s.get('radio')!r}, source {s.get('source')!r}")
        check(s["track"] == 1 and s["ringing"], f"track {s['track']}, ringing {s['ringing']}")
        d.cmd("alarm", "stop")
        s, ok = d.wait_for(lambda s: s.get("radio") == "off", 5)
        check(ok, f"radio {s.get('radio')!r} after the alarm stopped")
        check(s["volume"] == vol, f"volume {s['volume']}, was {vol}")
    finally:
        alarm_reset(d)


def alarm_default_radio(d, opts):
    try:
        settings_post(d, "alarm_sound=radio\n")
        d.cmd("alarm", "ring")
        s, ok = d.wait_for(lambda s: s.get("radio") in ("connecting", "playing") and s.get("source") == "stream", 15)
        check(ok, f"alarm: radio {s.get('radio')!r}, source {s.get('source')!r}")
    finally:
        alarm_reset(d)


def alarm_card_fallback(d, opts):
    try:
        settings_post(d, "alarm_sound=card\n")
        d.test_cmd("root:/no-such-folder")
        d.wait_for(lambda s: s.get("card") in ("empty", "nocard"), 30)
        d.cmd("alarm", "ring")
        s, ok = d.wait_for(lambda s: s.get("radio") in ("connecting", "playing") and s.get("source") == "stream", 15)
        check(ok, f"alarm with an empty card: radio {s.get('radio')!r}, source {s.get('source')!r}")
    finally:
        alarm_reset(d)
        d.cmd("sd", "rescan")
        d.wait_for(lambda s: s.get("card") == "ready", 30)


def card_read_stops(d, opts):
    # the card stops answering mid-track (pulled): the player must notice, not show "playing" in silence
    need_tracks(d, 1)
    play_card(d, "0")
    sound_moves(d, "before the card went away")
    try:
        d.test_cmd("yank")
        s, ok = d.wait_for(lambda s: s.get("radio") != "playing", 60, every=2)
        check(ok, f"still 'playing' 60 s after the card went away, position {s.get('position_s')}")
        check(s.get("card") == "nocard" and s.get("radio") == "off",
              f"card {s.get('card')!r}, radio {s.get('radio')!r}, expected nocard / off")
    finally:
        d.cmd("sd", "stop")
        d.cmd("sd", "rescan")
        d.wait_for(lambda s: s.get("card") == "ready", 30)


def radio_tap_plays_station(d, opts):
    # the radio page says STOPPED while the card plays: its toggle plays the station, it does not stop the card
    need_tracks(d, 1)
    play_card(d, "0")
    d.cmd("radio", "toggle")
    s, ok = d.wait_for(lambda s: s.get("source") == "stream" and s.get("radio") in ("connecting", "playing"), 15)
    check(ok, f"after the radio toggle: radio {s.get('radio')!r}, source {s.get('source')!r}")
    d.cmd("radio", "stop")


def rescan_keeps_track(d, opts):
    # reading the card again keeps the track just played, not the one remembered at boot
    n = need_tracks(d, 3)
    d.cmd("sd", "rescan")
    s, _ = d.wait_for(lambda s: s.get("card") == "ready", 30)
    k = (s["track"] + 1) % n
    play_card(d, str(k))
    d.cmd("sd", "stop")
    d.cmd("sd", "rescan")
    time.sleep(1)
    s, _ = d.wait_for(lambda s: s.get("card") == "ready", 30)
    check(s["track"] == k, f"after a rescan the track is {s['track']}, was {k}")


def sd_play_after_boot(d, opts):
    need_tracks(d, 5)
    play_card(d, "4")
    time.sleep(4)  # the playing track is saved every 2 s
    d.cmd("sd", "stop")
    input("  restart the board (RESET or power), wait for the clock, then press Enter ")
    d.cmd("sd", "play")
    s, ok = d.wait_for(lambda s: s.get("radio") == "playing" and s.get("source") == "card", 30)
    check(ok, f"radio {s.get('radio')!r} after sd play")
    check(s["track"] == 4, f"sd play after a restart started track {s['track']}, expected 4")


def alarm_tries_new_card(d, opts):
    # no tracks when the board started, music put in since: the card alarm plays it
    need_tracks(d, 1)
    try:
        settings_post(d, "alarm_sound=card\n")
        d.test_cmd("root:/no-such-folder")
        d.wait_for(lambda s: s.get("card") == "empty", 30)
        d.test_cmd("unroot")
        d.cmd("alarm", "ring")
        s, ok = d.wait_for(lambda s: s.get("radio") == "playing" and s.get("source") == "card", 30)
        check(ok, f"alarm: radio {s.get('radio')!r}, source {s.get('source')!r}, card {s.get('card')!r}")
    finally:
        alarm_reset(d)
        d.cmd("sd", "rescan")
        d.wait_for(lambda s: s.get("card") == "ready", 30)


def alarm_falls_back_while_ringing(d, opts):
    # the card stops reading while the alarm plays it: the alarm goes on with the radio
    need_tracks(d, 1)
    try:
        settings_post(d, "alarm_sound=card\n")
        d.cmd("alarm", "ring")
        s, ok = d.wait_for(lambda s: s.get("radio") == "playing" and s.get("source") == "card", 20)
        check(ok, f"alarm: radio {s.get('radio')!r}, source {s.get('source')!r}")
        d.test_cmd("yank")
        s, ok = d.wait_for(lambda s: s.get("source") == "stream" and s.get("radio") in ("connecting", "playing"),
                           60, every=2)
        check(ok, f"after the card stopped: radio {s.get('radio')!r}, source {s.get('source')!r}, ringing "
                  f"{s.get('ringing')}")
        check(s.get("ringing"), "the alarm stopped ringing")
    finally:
        alarm_reset(d)
        d.cmd("sd", "rescan")
        d.wait_for(lambda s: s.get("card") == "ready", 30)


def alarm_in_app_keeps_sound(d, opts):
    # an alarm rings while an app holds the speaker: closing the app leaves the alarm's sound alone
    need_tracks(d, 3)
    play_card(d, "2")
    time.sleep(12)
    d.cmd("app", "blackjack")
    d.wait_for(lambda s: s.get("radio") in ("off", "paused"), 5)
    try:
        settings_post(d, "alarm_sound=card\n")
        d.cmd("alarm", "ring")
        s, ok = d.wait_for(lambda s: s.get("radio") == "playing" and s.get("source") == "card", 20)
        check(ok, f"alarm: radio {s.get('radio')!r}, source {s.get('source')!r}")
        d.cmd("app", "close")
        time.sleep(4)
        s = d.state()
        check(s.get("ringing") and s.get("radio") == "playing", f"ringing {s.get('ringing')}, radio {s.get('radio')!r}")
        check(s["position_s"] < 10, f"closing the app jumped the alarm's track to {s['position_s']} s")
    finally:
        alarm_reset(d)
        d.cmd("app", "close")


def stop_all(d, opts):
    d.cmd("sd", "stop")
    s, ok = d.wait_for(lambda s: s.get("radio") == "off", 5)
    check(ok, f"radio {s.get('radio')!r} after sd stop")


TESTS = [
    ("rescan_counts", rescan_counts, False),
    ("radio_still_plays", radio_still_plays, False),
    ("plays_first", plays_first, False),
    ("advances_at_eof", advances_at_eof, False),
    ("pause_holds", pause_holds, False),
    ("next_prev_wrap", next_prev_wrap, False),
    ("stop_while_paused", stop_while_paused, False),
    ("next_while_paused", next_while_paused, False),
    ("shuffle_keeps_track", shuffle_keeps_track, False),
    ("m4a_after_stream", m4a_after_stream, False),
    ("app_resumes_card", app_resumes_card, False),
    ("all_bad_files", all_bad_files, False),
    ("play_after_boot", play_after_boot, True),
    ("card_pulled", card_pulled, True),
    ("remembers_track", remembers_track, True),
    ("sd_play_after_boot", sd_play_after_boot, True),
    ("page_exists", page_exists, False),
    ("page_tap_keys", page_tap_keys, False),
    ("page_hold_rescans", page_hold_rescans, False),
    ("settings_lists_music", settings_lists_music, False),
    ("old_page_names", old_page_names, False),
    ("card_read_stops", card_read_stops, False),
    ("radio_tap_plays_station", radio_tap_plays_station, False),
    ("rescan_keeps_track", rescan_keeps_track, False),
    ("setting_roundtrip", setting_roundtrip, False),
    ("alarm_tries_new_card", alarm_tries_new_card, False),
    ("alarm_falls_back_while_ringing", alarm_falls_back_while_ringing, False),
    ("alarm_in_app_keeps_sound", alarm_in_app_keeps_sound, False),
    ("alarm_plays_card", alarm_plays_card, False),
    ("alarm_default_radio", alarm_default_radio, False),
    ("alarm_card_fallback", alarm_card_fallback, False),
    ("stop_all", stop_all, False),
]


SOAK_EVERY_S = 30
SOAK_MIN_HEAP = 30000


def soak(d, hours):
    """Plays the whole card for `hours`; returns 0 on a clean run."""
    status = lambda: json.loads(d.request("GET", "/status")[1])
    d.cmd("sd", "rescan")
    s, ok = d.wait_for(lambda s: s.get("card") == "ready", 60)
    if not ok:
        print(f"FAIL soak: card {s.get('card')!r}")
        return 1
    d.cmd("sd", "0")
    start = time.time()
    end = start + hours * 3600
    uptime = status()["uptime_s"]
    min_heap, longest, misses, tracks = 1 << 30, 0, 0, set()
    track, track_since = None, time.time()
    try:
        while time.time() < end:
            time.sleep(SOAK_EVERY_S)
            try:
                st, s = status(), d.state()
                misses = 0
            except Exception as e:  # Wi-Fi drops for a moment: three in a row is a failure
                misses += 1
                if misses >= 3:
                    raise AssertionError(f"no answer three times: {e}")
                continue
            now = time.time()
            if st["uptime_s"] < uptime:
                raise AssertionError(f"the board restarted (uptime {st['uptime_s']} s, was {uptime} s, "
                                     f"reset {st.get('reset')!r})")
            uptime = st["uptime_s"]
            min_heap = min(min_heap, st["heap_free"])
            if st["heap_free"] < SOAK_MIN_HEAP:
                raise AssertionError(f"heap_free {st['heap_free']}")
            if s.get("radio") != "playing" or s.get("source") != "card":
                raise AssertionError(f"radio {s.get('radio')!r}, source {s.get('source')!r}, track {s.get('track')}")
            longest = max(longest, s.get("duration_s", 0))
            if s.get("track") != track:
                track, track_since = s.get("track"), now
                tracks.add(track)
            elif now - track_since > max(longest, 60) + 30 + SOAK_EVERY_S:
                raise AssertionError(f"track {track} has played for {now - track_since:.0f} s "
                                     f"(longest {longest} s), position {s.get('position_s')}")
            print(f"  {time.strftime('%H:%M:%S')} track {track:>3} {s.get('position_s', 0):>4}/"
                  f"{s.get('duration_s', 0):<4} heap {st['heap_free']:>6} min {min_heap:>6} "
                  f"rssi {st.get('rssi')}", flush=True)
    except AssertionError as e:
        print(f"FAIL soak after {(time.time() - start) / 60:.0f} min: {e}; min heap_free {min_heap}")
        return 1
    finally:
        try:
            d.cmd("sd", "stop")
        except Exception:
            pass
    print(f"PASS soak {hours} h: {len(tracks)} tracks played, min heap_free {min_heap}")
    return 0


def main(argv):
    args = [a for a in argv[1:]]
    opts = {"manual": "--manual" in args, "expect": None}
    if "--expect" in args:
        i = args.index("--expect")
        opts["expect"] = int(args[i + 1])
        del args[i:i + 2]
    args = [a for a in args if a != "--manual"]
    if "--soak" in args:
        i = args.index("--soak")
        hours = float(args[i + 1])
        del args[i:i + 2]
        return soak(Device(args[0]), hours)
    if not args:
        print(__doc__)
        return 2
    d = Device(args[0])
    names = args[1:]
    known = {n for n, _, _ in TESTS}
    for n in names:
        if n not in known:
            print(f"unknown test {n}")
            return 2
    failed = 0
    for name, fn, manual in TESTS:
        if names and name not in names:
            continue
        if not names and manual and not opts["manual"]:
            continue
        try:
            fn(d, opts)
            print(f"PASS {name}")
        except Skip as e:
            print(f"SKIP {name}: {e}")
        except Exception as e:  # an HTTP error is a failure of that test, not of the run
            failed += 1
            print(f"FAIL {name}: {e}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
