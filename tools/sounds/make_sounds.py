#!/usr/bin/env python3
"""Render the alert sounds from short MIDI phrases, in two packs:

  day    data/sounds/*.wav        the default: warm dashboard chimes, all mids, nothing glassy
  night  data/sounds/night/*.wav  the same melodies after hours: saws, metal, tape grit, slapback,
                                  bitcrush, and a lurching, pitched-down "bad news"
  starship-day / starship-night   synthesized computer-panel blips, chirps and bells (numpy: additive
                                  for day, subtractive for night), the night watch over an engine hum
  faire  data/sounds/faire/*.wav  a renaissance faire: lute, harp, harpsichord, recorder, horn,
                                  bagpipe drone, tabor, in the old modes
  overdrive  data/sounds/overdrive/*.wav  seventies prog rock meets a sixteen-bit RPG: rotary organ,
                                  overdriven neoclassical guitar, square lead, harp, brass, timpani

Needs fluidsynth, ffmpeg and the FluidR3 GM soundfont (MIT licence, so the rendered audio can ship).
Each phrase is a few layered General MIDI instruments, optionally run through its own `fx` (ffmpeg
filters), then the pack's TONE (EQ), then a maximizer driven `drive` dB (default 4). The finish is
the first of these that's installed: ZaMaximX2 (ZAM plugins: a brickwall maximizer, so short chimes
carry over game audio without ever clipping), LSP Plugins' limiter, or ffmpeg's alimiter. The night
pack also goes through ZamAutoSat (analog-style saturation) when it's there.

    python3 tools/sounds/make_sounds.py [--soundfont /usr/share/soundfonts/FluidR3_GM.sf2] [--pack day|night|starship-day|starship-night|faire|overdrive] [--lab DIR]
"""
import argparse, os, struct, subprocess, sys, tempfile

# General MIDI programs used here.
RHODES, CELESTA, VIBES, MARIMBA, BELLS, WARM_PAD = 4, 8, 11, 12, 14, 89
DIST_GUITAR, SYNTH_BASS, CHOIR, SQUARE, SAW = 30, 38, 52, 80, 81
METAL_PAD, SWEEP_PAD, TAIKO, SYNTH_DRUM, REVERSE_CYMBAL = 93, 95, 116, 118, 119
HARPSICHORD, DULCIMER, LUTE, HARP, FRENCH_HORN, OBOE, BASSOON, RECORDER, BAGPIPE = 6, 15, 24, 46, 60, 68, 70, 74, 109
DRUMS = 128  # not a program: the layer plays General MIDI percussion (channel 10); notes are drums
TABOR, TAMBOURINE = 45, 54  # percussion notes: low tom (a tabor), tambourine
PERC_ORGAN, ROCK_ORGAN, CHURCH_ORGAN, OD_GUITAR, TIMPANI, STRINGS, ORCH_HIT, BRASS = 17, 18, 19, 29, 47, 48, 55, 61

# Each phrase: beat length in seconds, maximizer drive, and layers of (program, velocity scale,
# notes). Notes are (start beat, MIDI note, length in beats, velocity). The voice is a warm,
# car-dashboard kind of chime: a Rhodes for the round body, a vibraphone (and a little celesta or
# tubular bell) over it for the clear "ding", all in the mids - roughly middle C to two octaves up.
PHRASES = {
    # A tell: a soft rising fourth, the classic "ding-dong" turned up.
    "tell": dict(beat=0.17, layers=[
        (RHODES, 1.0, [(0, 67, 1.6, 92), (1, 72, 3, 100)]),
        (VIBES, 0.75, [(0, 79, 1.6, 92), (1, 84, 3, 100)]),
        (CELESTA, 0.5, [(0, 67, 1.6, 92), (1, 72, 3, 100)])]),
    # Something to react to: G-E-G-E, a little insistent, still round.
    "alert": dict(beat=0.12, layers=[
        (RHODES, 1.0, [(0, 67, 1, 110), (1, 64, 1, 108), (2, 67, 1, 110), (3, 64, 3, 112)]),
        (VIBES, 0.9, [(0, 79, 1, 100), (1, 76, 1, 100), (2, 79, 1, 100), (3, 76, 3, 100)]),
        (CELESTA, 0.4, [(0, 79, 1, 100), (1, 76, 1, 100), (2, 79, 1, 100), (3, 76, 3, 100)])]),
    # A kit upgrade dropped: a quick major arpeggio up an octave.
    "upgrade": dict(beat=0.095, layers=[
        (RHODES, 1.0, [(0, 60, 1, 95), (1, 64, 1, 100), (2, 67, 1, 105), (3, 72, 4, 112)]),
        (VIBES, 0.9, [(0, 72, 1, 95), (1, 76, 1, 100), (2, 79, 1, 105), (3, 84, 4, 112)]),
        (CELESTA, 0.5, [(0, 72, 1, 95), (1, 76, 1, 100), (2, 79, 1, 105), (3, 84, 4, 112)])]),
    # Something on your treasure hunt list: the arpeggio runs on and lands on a chord over a pad.
    "found": dict(beat=0.105, layers=[
        (RHODES, 1.0, [(0, 60, 1, 92), (1, 64, 1, 96), (2, 67, 1, 100), (3, 72, 1, 104), (4, 76, 1, 108),
                       (5, 79, 6, 112), (5, 72, 6, 100), (5, 67, 6, 95)]),
        (VIBES, 0.75, [(0, 72, 1, 92), (1, 76, 1, 96), (2, 79, 1, 100), (3, 84, 1, 100), (4, 88, 1, 100), (5, 91, 6, 100)]),
        (CELESTA, 0.45, [(3, 84, 1, 100), (4, 88, 1, 100), (5, 91, 6, 100)]),
        (WARM_PAD, 0.5, [(5, 60, 6, 90), (5, 67, 6, 85), (5, 76, 6, 80)])]),
    # A timer ran out: two even notes, the "your attention please" of a dashboard.
    "timer": dict(beat=0.24, layers=[
        (RHODES, 1.0, [(0, 69, 1.8, 108), (2, 69, 4, 108)]),
        (BELLS, 0.55, [(0, 69, 1.8, 100), (2, 69, 4, 100)]),
        (VIBES, 0.6, [(0, 69, 1.8, 100), (2, 69, 4, 100)])]),
    # Bad news: a falling fifth, low-mid rather than low.
    "low": dict(beat=0.17, layers=[
        (RHODES, 1.0, [(0, 62, 1, 110), (1, 55, 4, 118)]),
        (MARIMBA, 0.6, [(0, 62, 1, 110), (1, 55, 4, 118)]),
        (VIBES, 0.65, [(0, 74, 1, 100), (1, 67, 4, 100)])]),
}

# The tone shaping before the maximizer: no rumble, a wide lift in the mids, a touch of presence
# so it stays clear, and only the very top (the glassy part) eased off.
TONE = ("highpass=f=120,equalizer=f=900:t=q:w=0.9:g=3,equalizer=f=2800:t=q:w=1.4:g=5,highshelf=f=6000:g=-6")


# After hours. The same contours as the day pack (so a tell still sounds like a tell), played on
# detuned saws, metallic pads and tom hits, then pushed through slapback, flange, bitcrush and
# tape-ish saturation. Still mid-heavy: the grit lives at 300 Hz - 3 kHz, not in the treble.
NIGHT = {
    "tell": dict(beat=0.17, fx="flanger=delay=2:depth=3:speed=0.25:regen=-20,aecho=0.8:0.55:95:0.35", layers=[
        (RHODES, 0.85, [(0, 67, 1.6, 92), (1, 72, 3, 100)]),
        (SAW, 0.45, [(0, 55, 1.6, 92), (1, 60, 3, 100)]),
        (METAL_PAD, 0.55, [(0, 67, 1.6, 92), (1, 72, 3, 100)])]),
    "alert": dict(beat=0.12, fx="acrusher=bits=8:mix=0.35:samples=2,aecho=0.8:0.45:60:0.3,asoftclip=type=tanh", layers=[
        (SAW, 1.0, [(0, 67, 1, 110), (1, 64, 1, 108), (2, 67, 1, 110), (3, 64, 3, 112)]),
        (SYNTH_DRUM, 0.7, [(0, 48, 1, 110), (1, 45, 1, 105), (2, 48, 1, 110), (3, 45, 2, 115)]),
        (RHODES, 0.5, [(0, 79, 1, 100), (1, 76, 1, 100), (2, 79, 1, 100), (3, 76, 3, 100)])]),
    "upgrade": dict(beat=0.095, drive=6, fx="chorus=0.6:0.9:50|70:0.4|0.32:0.25|0.4:2|2.3,aecho=0.8:0.4:75:0.3", layers=[
        (SAW, 0.8, [(0, 48, 1, 95), (1, 52, 1, 100), (2, 55, 1, 105), (3, 60, 4, 112)]),
        (RHODES, 0.8, [(0, 60, 1, 95), (1, 64, 1, 100), (2, 67, 1, 105), (3, 72, 4, 112)]),
        (VIBES, 0.45, [(0, 72, 1, 95), (1, 76, 1, 100), (2, 79, 1, 105), (3, 84, 4, 112)])]),
    "found": dict(beat=0.105, fx="aphaser=type=t:speed=0.5:decay=0.5,aecho=0.8:0.6:120|240:0.3|0.18", layers=[
        (SAW, 0.75, [(0, 60, 1, 92), (1, 64, 1, 96), (2, 67, 1, 100), (3, 72, 1, 104), (4, 76, 1, 108), (5, 79, 6, 112)]),
        (RHODES, 0.8, [(5, 72, 6, 100), (5, 67, 6, 95), (5, 64, 6, 90)]),
        (SWEEP_PAD, 0.6, [(4, 48, 7, 100), (4, 55, 7, 95)]),
        (REVERSE_CYMBAL, 0.35, [(1, 60, 4, 90)])]),
    "timer": dict(beat=0.24, fx="aecho=0.8:0.5:180:0.4,acrusher=bits=10:mix=0.2", layers=[
        (BELLS, 0.8, [(0, 69, 1.8, 105), (2, 69, 4, 105)]),
        (TAIKO, 0.8, [(0, 45, 1, 115), (2, 45, 1, 115)]),
        (SAW, 0.35, [(0, 57, 1.8, 100), (2, 57, 4, 100)])]),
    # Someone stumbles in and yells: a power fifth on a fuzz guitar, a low choir, a synth bass,
    # all slurred down three semitones, wobbling, crushed and clipped.
    "low": dict(beat=0.17, drive=3, fx=("rubberband=pitch=0.84,vibrato=f=5:d=0.35,acrusher=bits=6:mix=0.3:samples=3,"
                                        "asoftclip=type=atan,aecho=0.7:0.5:70|140:0.4|0.25"), layers=[
        (DIST_GUITAR, 0.9, [(0, 50, 1, 110), (0, 57, 1, 105), (1, 43, 4, 118), (1, 50, 4, 112)]),
        (CHOIR, 0.7, [(0, 62, 1, 110), (1, 55, 4, 118)]),
        (SYNTH_BASS, 0.8, [(0, 38, 1, 110), (1, 31, 4, 118)])]),
}
NIGHT_TONE = ("highpass=f=90,equalizer=f=700:t=q:w=1:g=3,equalizer=f=2600:t=q:w=1.4:g=1,highshelf=f=4200:g=-11,lowpass=f=7500")



# A renaissance faire in an old kingdom: lute and harp, a harpsichord, a recorder, a hunting horn,
# a bagpipe drone and a tabor. Tunes are original, in the old modes (Dorian, Mixolydian,
# Phrygian), kept low enough that nothing gets shrill; a stone hall's echo around them.
FAIRE = {
    # A tell: a lute's rising fourth with the harp a breath behind.
    "tell": dict(beat=0.16, drive=8, fx="highshelf=f=3000:g=-5,afade=t=out:st=1.0:d=0.5", layers=[
        (LUTE, 1.0, [(0, 69, 1.5, 100), (1, 74, 2.5, 105)]),
        (HARP, 0.6, [(0.15, 62, 1.5, 95), (1.15, 69, 2, 100)])]),
    # Something to react to: a hunting horn's call, tantivy, over the tabor.
    "alert": dict(beat=0.11, layers=[
        (FRENCH_HORN, 1.0, [(0, 67, 0.8, 110), (1, 67, 0.8, 105), (2, 67, 0.8, 110), (3, 74, 3, 118)]),
        (DRUMS, 0.8, [(0, TABOR, 1, 110), (2, TABOR, 1, 105), (3, TABOR, 1, 118)])]),
    # A kit upgrade: a harpsichord flourish up a Mixolydian G, the recorder answering.
    "upgrade": dict(beat=0.085, drive=6, fx="highshelf=f=3000:g=-7", layers=[
        (HARPSICHORD, 0.9, [(0, 55, 1, 95), (1, 59, 1, 100), (2, 62, 1, 105), (3, 65, 1, 105), (4, 67, 4, 112)]),
        (RECORDER, 0.8, [(4, 74, 4, 105)]),
        (LUTE, 0.6, [(4, 55, 4, 100), (4, 62, 4, 95)])]),
    # A hunt item found: a run up D on recorder and lute over a bagpipe drone, the tambourine
    # shaking, landing on an open fifth.
    "found": dict(beat=0.1, drive=5, layers=[
        (RECORDER, 0.9, [(0, 62, 1, 100), (1, 64, 1, 100), (2, 66, 1, 104), (3, 67, 1, 104), (4, 69, 1, 108), (5, 74, 6, 112)]),
        (LUTE, 0.9, [(0, 50, 1, 100), (2, 54, 1, 100), (4, 57, 1, 104), (5, 62, 6, 110), (5, 69, 6, 105)]),
        (BAGPIPE, 0.3, [(0, 50, 11, 90), (0, 57, 11, 85)]),
        (DULCIMER, 0.5, [(5, 74, 6, 100), (5, 69, 6, 95)]),
        (DRUMS, 0.6, [(0, TAMBOURINE, 1, 90), (2, TAMBOURINE, 1, 95), (4, TAMBOURINE, 1, 100), (5, TABOR, 1, 110)])]),
    # A timer ran out: the tower bell strikes twice, a lute chord under the second.
    "timer": dict(beat=0.2, fx="afade=t=out:st=1.6:d=0.6", layers=[
        (BELLS, 0.8, [(0, 62, 1.5, 105), (2, 62, 3, 110)]),
        (LUTE, 0.7, [(2, 50, 3, 100), (2, 57, 3, 95), (2, 62, 3, 95)]),
        (DRUMS, 0.5, [(0, TABOR, 1, 100), (2, TABOR, 1, 105)])]),
    # Bad news: a Phrygian fall on bassoon and oboe, a slow tabor beneath.
    "low": dict(beat=0.18, layers=[
        (BASSOON, 1.0, [(0, 58, 1, 110), (1, 57, 1, 110), (2, 50, 4, 118)]),
        (OBOE, 0.55, [(0, 65, 1, 100), (1, 64, 1, 100), (2, 62, 4, 105)]),
        (DRUMS, 0.8, [(0, TABOR, 1, 110), (2, TABOR, 1, 118)])]),
}
for _p in FAIRE.values():  # each phrase's own shaping, then a stone hall
    _p["fx"] = ",".join(x for x in (_p.get("fx"), "aecho=0.8:0.45:60|130:0.25|0.15") if x)
FAIRE_TONE = ("highpass=f=100,equalizer=f=800:t=q:w=0.9:g=2.5,equalizer=f=2600:t=q:w=1.4:g=1,highshelf=f=5000:g=-8")


# Seventies prog rock meets a sixteen-bit RPG: a tonewheel organ through a rotary speaker, an
# overdriven guitar playing neoclassical runs (harmonic minor, Phrygian dominant) and power chords,
# a square-wave lead, harp broken chords, brass, timpani. Tunes are original; the drive lives in the
# mids and the fizz on top is shelved away.
LESLIE = "vibrato=f=6.5:d=0.12,tremolo=f=6.5:d=0.22"  # a fast rotary speaker, roughly
CAB = "lowpass=f=4500,equalizer=f=2800:t=q:w=1:g=-4"  # a 4x12 guitar cabinet: no fizz above it
OVERDRIVE = {
    # A tell: the organ rises a fourth, a harp broken chord answers, a square wave sparkles above.
    "tell": dict(beat=0.15, fx=LESLIE + ",afade=t=out:st=1.1:d=0.5", layers=[
        (ROCK_ORGAN, 1.0, [(0, 64, 1.4, 100), (1, 69, 2.6, 105), (1, 60, 2.6, 90)]),
        (HARP, 0.7, [(1.2, 57, 1, 95), (1.45, 60, 1, 95), (1.7, 64, 1.5, 100)]),
        (SQUARE, 0.22, [(0, 76, 1.4, 90), (1, 81, 2, 95)])]),
    # Something to react to: a harmonic-minor run down on the guitar into an E power chord, an
    # organ stab and a dark orchestra hit.
    "alert": dict(beat=0.075, drive=5, fx=CAB + ",lowpass=f=3200,afade=t=out:st=1.1:d=0.4", layers=[
        (OD_GUITAR, 1.0, [(0, 64, 1, 110), (1, 63, 1, 108), (2, 60, 1, 108), (3, 59, 1, 108),
                          (4, 52, 5, 118), (4, 59, 5, 115), (4, 64, 5, 110)]),
        (ROCK_ORGAN, 0.8, [(4, 52, 5, 110), (4, 59, 5, 105), (4, 64, 5, 105)]),
        (ORCH_HIT, 0.18, [(4, 52, 2, 110)])]),
    # A kit upgrade: a square-wave Lydian arpeggio (that raised fourth: the bright, "something good"
    # mode) with the harp doubling, over a held organ chord.
    "upgrade": dict(beat=0.075, fx="afade=t=out:st=1.0:d=0.5", layers=[
        (SQUARE, 0.8, [(0, 65, 1, 100), (1, 69, 1, 100), (2, 71, 1, 105), (3, 72, 1, 105), (4, 76, 4, 110)]),
        (HARP, 0.8, [(0, 53, 1, 100), (1, 57, 1, 100), (2, 59, 1, 105), (3, 60, 1, 105), (4, 64, 4, 110)]),
        (PERC_ORGAN, 0.8, [(0, 53, 8, 100), (0, 60, 8, 95), (0, 64, 8, 95)])]),
    # A hunt item found: brass climbs C-E-G-C, steps to the leading tone and home; organ and guitar
    # chords C - G/B - C, a timpani roll into the last chord, strings underneath.
    "found": dict(beat=0.12, drive=5, fx=CAB + ",afade=t=out:st=1.7:d=0.5", layers=[
        (BRASS, 1.0, [(0, 60, 1, 105), (1, 64, 1, 105), (2, 67, 1, 108), (3, 72, 1.5, 112), (4.5, 71, 0.5, 105),
                      (5, 72, 5, 115)]),
        (ROCK_ORGAN, 0.8, [(0, 48, 3, 100), (0, 55, 3, 95), (3, 47, 2, 100), (3, 55, 2, 95), (5, 48, 5, 105), (5, 55, 5, 100)]),
        (OD_GUITAR, 0.55, [(0, 48, 3, 105), (0, 55, 3, 100), (5, 48, 5, 110), (5, 55, 5, 105)]),
        (TIMPANI, 0.8, [(4.0, 43, 0.25, 90), (4.25, 43, 0.25, 95), (4.5, 43, 0.25, 100), (4.75, 43, 0.25, 105), (5, 36, 3, 118)]),
        (STRINGS, 0.5, [(5, 60, 5, 95), (5, 64, 5, 90), (5, 67, 5, 90)])]),
    # A timer ran out: two percussive organ stabs, A minor then D minor, a harp spilling down.
    "timer": dict(beat=0.2, fx=LESLIE + ",afade=t=out:st=1.4:d=0.5", layers=[
        (PERC_ORGAN, 1.0, [(0, 57, 1.2, 108), (0, 60, 1.2, 105), (0, 64, 1.2, 105),
                           (2, 50, 3, 110), (2, 57, 3, 105), (2, 62, 3, 105)]),
        (HARP, 0.7, [(2, 74, 1, 95), (2.25, 69, 1, 95), (2.5, 65, 1, 95), (2.75, 62, 2, 100)])]),
    # Bad news: the Phrygian sigh (F down to E) on organ and guitar, then a low E power chord, the
    # church organ and a timpani hit.
    "low": dict(beat=0.17, drive=5, fx=CAB + ",asoftclip=type=tanh,afade=t=out:st=1.5:d=0.5", layers=[
        (OD_GUITAR, 0.9, [(0, 65, 1, 108), (1, 64, 1, 106), (2, 40, 4, 118), (2, 47, 4, 115)]),
        (CHURCH_ORGAN, 0.7, [(0, 53, 2, 100), (2, 40, 4, 110), (2, 52, 4, 105), (2, 55, 4, 100)]),
        (TIMPANI, 0.9, [(2, 40, 3, 120)])]),
}
OVERDRIVE_TONE = ("highpass=f=90,equalizer=f=750:t=q:w=0.9:g=2.5,equalizer=f=2600:t=q:w=1.4:g=0.5,"
                  "highshelf=f=4500:g=-9,lowpass=f=8000")

# --- Starship packs: synthesized, not played ------------------------------------------------------
# Computer-panel sounds in the spirit of a starship bridge, all original synthesis (numpy), no FM.
# One score (which notes each alert plays) and three interchangeable voices:
#   additive     sums of sine partials, each with its own decay; bells from inharmonic partials
#   subtractive  band-limited saw/pulse through a resonant state-variable low-pass with a cutoff envelope
#   wavetable    single-cycle tables morphing sine -> hollow -> bright -> vocal-ish, scanned per note
# The day watch ships the additive voice, the night watch the subtractive one (lower, softer,
# wider, slower, over a faint engine hum). `--lab DIR` renders every voice for both watches.
SR = 44100

def _np():
    import numpy as np  # only the starship packs need numpy
    return np

def _freq(f0, f1, n):
    np = _np()
    t = np.arange(n) / n
    return np.full(n, float(f0)) if not f1 else f0 * (f1 / f0) ** t

def _env(n, a, shape="decay"):
    """Attack `a` seconds, then: "decay" (exponential to silence), "hold" (sustain, short fade)."""
    np = _np()
    e = np.ones(n)
    na = max(1, min(n, int(a * SR)))
    e[:na] = np.linspace(0, 1, na)
    rest = n - na
    if shape == "decay":
        e[na:] = np.exp(-5 * np.linspace(0, 1, rest))
    else:
        nf = min(rest, int(0.12 * SR))
        e[n - nf:] *= np.linspace(1, 0, nf) ** 2
    return e

# --- additive -------------------------------------------------------------------------------------
PARTIALS = {  # (ratio, amplitude, decay speed: higher partials die first)
    "blip": [(1, 1.0, 1.0), (2, 0.3, 1.8), (3, 0.12, 2.5)],
    "bell": [(1, 1.0, 1.0), (2.0, 0.5, 1.4), (2.76, 0.35, 2.0), (4.07, 0.15, 3.2), (5.43, 0.06, 4.5)],
    "pad":  [(1, 1.0, 0.4), (2, 0.45, 0.6), (3, 0.2, 0.8), (1.004, 0.6, 0.4)],
    "sweep": [(1, 1.0, 0.6), (2, 0.4, 0.9), (3, 0.25, 1.2), (4, 0.1, 1.5)],
}

def additive(kind, f0, f1, dur, a, dark):
    np = _np()
    n = int(dur * SR)
    f = _freq(f0, f1, n)
    t = np.arange(n) / SR
    out = np.zeros(n)
    for ratio, amp, decay in PARTIALS[kind]:
        if dark and ratio > 2.5:
            amp *= 0.4  # the night watch keeps only the lower partials strong
        ph = 2 * np.pi * np.cumsum(f * ratio) / SR
        out += amp * np.sin(ph) * np.exp(-decay * (1.5 if kind == "pad" else 4) * t / dur)
    return out * _env(n, a, "hold" if kind == "pad" else "decay")

# --- subtractive ----------------------------------------------------------------------------------
def _blep(ph, dt):
    """PolyBLEP correction for a unit step at phase 0 (ph in [0,1), dt = f/SR)."""
    np = _np()
    out = np.zeros_like(ph)
    lo = ph < dt
    x = ph[lo] / dt[lo]
    out[lo] = x + x - x * x - 1
    hi = ph > 1 - dt
    x = (ph[hi] - 1) / dt[hi]
    out[hi] = x * x + x + x + 1
    return out

def saw(f):
    np = _np()
    dt = f / SR
    ph = np.cumsum(dt) % 1.0
    return 2 * ph - 1 - _blep(ph, dt)

def pulse(f, width=0.5):
    np = _np()
    dt = f / SR
    ph = np.cumsum(dt) % 1.0
    ph2 = (ph + width) % 1.0
    return (2 * ph - 1 - _blep(ph, dt)) - (2 * ph2 - 1 - _blep(ph2, dt))

def svf_lowpass(x, cutoff, q):
    """A state-variable low-pass (Simper's TPT form), cutoff per sample; stable when swept."""
    np = _np()
    g = np.tan(np.pi * np.clip(cutoff, 20, SR * 0.45) / SR)
    k = 1.0 / q
    a1 = 1 / (1 + g * (g + k))
    a2 = g * a1
    a3 = g * a2
    y = np.empty_like(x)
    ic1 = ic2 = 0.0
    for i in range(len(x)):  # a few thousand samples per alert: plain Python is fast enough
        v3 = x[i] - ic2
        v1 = a1[i] * ic1 + a2[i] * v3
        v2 = ic2 + a2[i] * ic1 + a3[i] * v3
        ic1 = 2 * v1 - ic1
        ic2 = 2 * v2 - ic2
        y[i] = v2
    return y

def subtractive(kind, f0, f1, dur, a, dark):
    np = _np()
    n = int(dur * SR)
    f = _freq(f0, f1, n)
    t = np.arange(n) / n
    if kind == "pad":
        src = (saw(f * 2 ** (-6 / 1200)) + saw(f * 2 ** (6 / 1200))) / 2
        cut = f * (2.0 + 3.0 * np.sin(np.pi * t))           # opens and closes slowly
        q = 1.2
    elif kind == "bell":
        src = pulse(f, 0.3)
        cut = f * (1.5 + 8 * np.exp(-6 * t))                 # a bright strike, then dark
        q = 4.0
    elif kind == "sweep":
        src = saw(f)
        cut = f * 3.0                                        # the filter follows the pitch
        q = 3.0
    else:  # blip: the classic "bloop", cutoff snapping shut
        src = pulse(f, 0.5) if not dark else saw(f)
        cut = f * (1.2 + 7 * np.exp(-14 * t))
        q = 3.5
    if dark:
        cut = cut * 0.6
    y = svf_lowpass(src, cut, q)
    return y * _env(n, a, "hold" if kind == "pad" else "decay")

# --- wavetable ------------------------------------------------------------------------------------
def _tables(size=2048):
    """Single cycles, built from a few harmonics each (so they're band-limited by construction):
    sine -> hollow (odd harmonics) -> bright (all harmonics) -> vocal (an "ah"-like formant)."""
    np = _np()
    ph = 2 * np.pi * np.arange(size) / size
    def h(amps):
        w = sum(a * np.sin((k + 1) * ph) for k, a in enumerate(amps))
        return w / np.abs(w).max()
    return np.array([h([1]), h([1, 0, 0.33, 0, 0.2, 0, 0.14]), h([1, 0.5, 0.33, 0.25, 0.2, 0.16]),
                     h([0.3, 0.5, 1.0, 0.8, 0.35, 0.15, 0.1])])

def wavetable(kind, f0, f1, dur, a, dark):
    np = _np()
    tabs = _tables()
    n = int(dur * SR)
    f = _freq(f0, f1, n)
    t = np.arange(n) / n
    pos = {"blip": 2.6 * np.exp(-4 * t), "bell": 3.0 * np.exp(-6 * t), "pad": 1.2 + 1.5 * np.sin(np.pi * t),
           "sweep": 2.8 * (1 - t)}[kind]                    # where in the tables each sample reads
    if dark:
        pos = pos * 0.55
    pos = np.clip(pos, 0, len(tabs) - 1.001)
    idx = (np.cumsum(f) / SR % 1.0) * tabs.shape[1]
    i0 = idx.astype(int)
    lo = pos.astype(int)
    frac = pos - lo
    out = tabs[lo, i0] * (1 - frac) + tabs[lo + 1, i0] * frac
    if kind == "pad":  # a second reader, detuned, for width
        idx2 = (np.cumsum(f * 1.004) / SR % 1.0) * tabs.shape[1]
        out = (out + tabs[lo, idx2.astype(int)] * (1 - frac) + tabs[lo + 1, idx2.astype(int)] * frac) / 2
    return out * _env(n, a, "hold" if kind == "pad" else "decay")

VOICES = {"additive": additive, "subtractive": subtractive, "wavetable": wavetable}

def mix(events, tail=0.3):
    """events: (start seconds, signal). Returns the sum, `tail` seconds longer for the echoes."""
    np = _np()
    end = max(t + len(x) / SR for t, x in events) + tail
    buf = np.zeros(int(end * SR) + 1)
    for t, x in events:
        i = int(t * SR)
        buf[i:i + len(x)] += x
    return buf

def hum(dur, f=82.5, gain=0.08):
    """A faint engine-room bed under the night watch: a low sine pair, faded in and out."""
    np = _np()
    n = int(dur * SR)
    t = np.arange(n) / SR
    x = np.sin(2 * np.pi * f * t) + 0.5 * np.sin(2 * np.pi * f * 1.5 * t)
    return x * np.sin(np.pi * t / dur) ** 2 * gain

# The score: per alert, (start s, kind, f0 Hz, f1 Hz glide or 0, duration s, level).
SCORE = {
    "tell": [(0.0, "blip", 659, 740, 0.08, 1.0), (0.10, "blip", 988, 0, 0.20, 0.9)],
    "alert": [(i * 0.11, "blip", 988 if i % 2 == 0 else 740, 0, 0.08, 0.85) for i in range(4)],
    "upgrade": [(0.0, "blip", 659, 0, 0.06, 0.8), (0.08, "blip", 880, 0, 0.06, 0.8), (0.16, "bell", 880, 0, 0.65, 0.9)],
    "found": [(i * 0.055, "blip", f, 0, 0.05, 0.7) for i, f in enumerate([880, 1175, 988, 1319, 1047, 1397, 1175])]
             + [(0.42, "pad", f, 0, 1.0, 0.45) for f in (587, 880, 1175)],
    "timer": [(0.0, "pad", 698, 0, 0.30, 0.9), (0.45, "pad", 698, 0, 0.30, 0.9), (0.90, "bell", 1047, 0, 0.6, 0.9)],
    "low": [(0.0, "sweep", 880, 523, 0.42, 1.0), (0.5, "sweep", 880, 440, 0.5, 1.0)],
    "low-night": [(0.0, "sweep", 440, 880, 0.28, 1.0), (0.28, "sweep", 880, 440, 0.34, 1.0),
                  (0.72, "sweep", 440, 880, 0.28, 1.0), (1.0, "sweep", 880, 440, 0.34, 1.0)],
}

def ship(day, voice):
    """The six alerts for one watch in one voice. Night: a fourth lower, softer, slower, a hum."""
    v = VOICES[voice]
    k, a, s = (1.0, 0.004, 1.0) if day else (0.75, 0.016, 1.25)
    out = {}
    for name in ("tell", "alert", "upgrade", "found", "timer", "low"):
        notes = SCORE["low-night" if name == "low" and not day else name]
        ev = [(t0 * s, v(kind, f0 * k, f1 * k, dur * s, a, not day) * lvl) for t0, kind, f0, f1, dur, lvl in notes]
        sig = mix(ev, 0.5)
        if not day:
            sig = mix([(0, sig), (0, hum(len(sig) / SR, 110 * k))], 0)
        out[name] = sig
    return out

STARSHIP_FX = {True: "aecho=0.8:0.4:55|110:0.22|0.1", False: "aecho=0.8:0.6:140|280:0.35|0.2,chorus=0.7:0.9:40:0.3:0.25:2"}
STARSHIP_TONE = {True: "highpass=f=150,equalizer=f=1000:t=q:w=1:g=2,highshelf=f=6000:g=-6",
                 False: "highpass=f=80,equalizer=f=800:t=q:w=1:g=2,highshelf=f=4000:g=-9,lowpass=f=7000"}

def starship(day, voice):
    return {name: dict(synth=(day, voice, name), fx=STARSHIP_FX[day], drive=4)
            for name in ("tell", "alert", "upgrade", "found", "timer", "low")}

# id: (phrases, subfolder of data/sounds, tone, saturate)
PACKS = {"day": (PHRASES, "", TONE, False), "night": (NIGHT, "night", NIGHT_TONE, True),
         "starship-day": (starship(True, "additive"), "starship-day", STARSHIP_TONE[True], False),
         "starship-night": (starship(False, "subtractive"), "starship-night", STARSHIP_TONE[False], False),
         "faire": (FAIRE, "faire", FAIRE_TONE, False),
         "overdrive": (OVERDRIVE, "overdrive", OVERDRIVE_TONE, False)}

def vlq(n):
    out = [n & 0x7F]
    n >>= 7
    while n:
        out.insert(0, (n & 0x7F) | 0x80)
        n >>= 7
    return bytes(out)

def midi(beat, layers, tpq=480):
    tempo = int(beat * 1_000_000)  # microseconds per quarter note = one beat
    events = [(0, 0, b"\xFF\x51\x03" + tempo.to_bytes(3, "big"))]  # (tick, order, bytes)
    for ch, (program, scale, notes) in enumerate(layers):
        if program == DRUMS:
            ch = 9
        else:
            events.append((0, 0, bytes([0xC0 | ch, program])))
        for start, note, length, vel in notes:
            v = max(1, min(127, int(vel * scale)))
            events.append((int(start * tpq), 2, bytes([0x90 | ch, note, v])))
            events.append((int((start + length) * tpq), 1, bytes([0x80 | ch, note, 0])))
    events.sort(key=lambda e: (e[0], e[1]))
    track, last = b"", 0
    for tick, _, ev in events:
        track += vlq(tick - last) + ev
        last = tick
    track += vlq(tpq * 2) + b"\xFF\x2F\x00"  # let the last notes ring
    return b"MThd" + struct.pack(">IHHH", 6, 0, 1, tpq) + b"MTrk" + struct.pack(">I", len(track)) + track

_SHIPS = {}
def _ship_cached(day, voice):
    if (day, voice) not in _SHIPS:
        _SHIPS[(day, voice)] = ship(day, voice)
    return _SHIPS[(day, voice)]

def render(name, p, tone, saturate, soundfont, outdir, tmp):
    mid, raw = os.path.join(tmp, name + ".mid"), os.path.join(tmp, name + ".raw.wav")
    if "synth" in p:  # synthesized here
        import wave
        np = _np()
        day, voice, which = p["synth"]
        x = _ship_cached(day, voice)[which]
        x = (x / max(1e-9, np.abs(x).max()) * 0.7 * 32767).astype(np.int16)
        with wave.open(raw, "wb") as wv:
            wv.setnchannels(1)
            wv.setsampwidth(2)
            wv.setframerate(SR)
            wv.writeframes(x.tobytes())
    else:  # played on the soundfont
        with open(mid, "wb") as f:
            f.write(midi(p["beat"], p["layers"]))
        subprocess.run(["fluidsynth", "-ni", "-q", "-g", "0.9", "-r", "44100", "-F", raw, soundfont, mid],
                       check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    out = os.path.join(outdir, name + ".wav")
    # Mono, silence trimmed from both ends, a short fade out; the phrase's effects, the pack's
    # tone, loudness evened out, then peaks held under -1 dB. 22 kHz is plenty for the mids.
    trim = ("aformat=channel_layouts=mono,silenceremove=start_periods=1:start_threshold=-60dB,areverse,"
            "silenceremove=start_periods=1:start_threshold=-55dB,afade=t=in:d=0.08,areverse")
    fx = ("," + p["fx"]) if p.get("fx") else ""
    sat = ",ladspa=file=ZamAutoSat-ladspa:plugin=ZamAutoSat"
    # ZaMaximX2 is stereo: widen, maximize (release 25 ms, `drive` dB in, -1 dB ceiling), fold back.
    zam = (",aformat=channel_layouts=stereo,ladspa=file=ZaMaximX2-ladspa:plugin=ZaMaximX2:"
           f"controls=c0=25|c1={p.get('drive', 4)}|c2=-1")
    lsp = ",ladspa=f=lsp-plugins-ladspa:p=http\\\\://lsp-plug.in/plugins/ladspa/limiter_mono:c=c12=0.89|c15=5|c18=4"
    names = {zam: "ZaMaximX2", lsp: "LSP limiter"}
    for s in ((sat, "") if saturate else ("",)):
        for limiter in (zam, lsp, ",alimiter=limit=0.89"):
            # Trim the end again after the effects: a fade or an echo can leave silence behind.
            endtrim = ",areverse,silenceremove=start_periods=1:start_threshold=-55dB,areverse"
            chain = trim + fx + endtrim + s + "," + tone + ",loudnorm=I=-16:TP=-1:LRA=11" + limiter
            r = subprocess.run(["ffmpeg", "-v", "error", "-y", "-i", raw, "-af", chain, "-ac", "1", "-ar", "22050",
                                "-c:a", "pcm_s16le", out], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            if r.returncode == 0:
                return out, names.get(limiter, "alimiter") + (" + ZamAutoSat" if s else "")
    sys.exit(f"{name}: " + r.stderr.decode(errors="replace"))

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--soundfont", default="/usr/share/soundfonts/FluidR3_GM.sf2")
    ap.add_argument("--out", default=os.path.join(os.path.dirname(__file__), "..", "..", "data", "sounds"))
    ap.add_argument("--pack", choices=sorted(PACKS), action="append", help="only these packs (default: all)")
    ap.add_argument("--lab", metavar="DIR", help="instead, render every starship voice for both watches into DIR/<voice>-<watch>/")
    a = ap.parse_args()
    if a.lab:
        with tempfile.TemporaryDirectory() as tmp:
            for voice in VOICES:
                for day in (True, False):
                    d = os.path.join(a.lab, f"{voice}-{'day' if day else 'night'}")
                    os.makedirs(d, exist_ok=True)
                    for name, p in starship(day, voice).items():
                        render(name, p, STARSHIP_TONE[day], False, a.soundfont, d, tmp)
                    print(d)
        return
    with tempfile.TemporaryDirectory() as tmp:
        for pack in a.pack or PACKS:
            phrases, sub, tone, saturate = PACKS[pack]
            outdir = os.path.join(a.out, sub)
            os.makedirs(outdir, exist_ok=True)
            for name, p in phrases.items():
                out, how = render(name, p, tone, saturate, a.soundfont, outdir, tmp)
                print(f"{pack:5s} {name:8s} {os.path.getsize(out) / 1024:6.1f} KB  ({how})")

if __name__ == "__main__":
    sys.exit(main())
