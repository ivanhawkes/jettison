#!/usr/bin/env python3
# Rebuilds the test sounds in source/test/content/audio, synthesised here so that nothing in
# them is anyone else's work: the four sounds the retired space sample played for its events (8c), a
# station's hum, a music loop and a line of dialogue, of which the test content keeps two of the events'
# sounds, the loop and the line, and the sounds of its hall's lamps; and the ground sample's engine and steps. The effects are
# written as WAV straight into the test content's audio; the music is
# written as WAV to the current directory and encoded with the reference FLAC encoder, which devenv
# does not carry:
#
#   nix shell nixpkgs#flac
#   python3 scripts/make-sample-sounds.py
#   flac --best --force --silent -o source/test/content/audio/music/drift.flac drift.wav
#
# One effect is there as Ogg Vorbis too, in one channel and in six, for the tests to hear it beside its WAV, by devenv's ffmpeg:
#
#   cd source/test/content/audio/effects
#   ffmpeg -bitexact -i docked.wav -map_metadata -1 -fflags +bitexact -flags:a +bitexact -c:a libvorbis -q:a 6 docked.ogg
#   ffmpeg -bitexact -i docked.wav -map_metadata -1 -af 'pan=5.1|c0=0.5*c0|c1=0.5*c0|c2=0.5*c0|c3=0.5*c0|c4=0.5*c0|c5=0.5*c0' \
#     -fflags +bitexact -flags:a +bitexact -c:a libvorbis -q:a 4 docked-5.1.ogg
#
# The effects are mono, as a positioned sound must be for miniaudio to place it, and the music is
# stereo. Everything is 48 kHz and 16-bit. The seed is fixed: the same script makes the same sounds.
import math, os, random, struct, wave

RATE = 48000
random.seed(11)
ROOT = os.path.join(
    os.path.dirname(os.path.abspath(__file__)), '..', 'source', 'test', 'content', 'audio')

def write(path, channels, frames):
    """frames: a list of floats (mono) or of (left, right) pairs, in [-1, 1]."""
    os.makedirs(os.path.dirname(path) or ".", exist_ok=True)
    data = bytearray()
    for frame in frames:
        for sample in (frame if channels == 2 else (frame,)):
            data += struct.pack('<h', int(round(max(-1.0, min(1.0, sample)) * 32767)))
    with wave.open(path, 'wb') as out:
        out.setnchannels(channels)
        out.setsampwidth(2)
        out.setframerate(RATE)
        out.writeframes(bytes(data))

def normalise(samples, peak):
    loudest = max(abs(s) for s in samples) or 1.0
    return [s * peak / loudest for s in samples]

def fade_ends(samples, seconds=0.004):
    """A few milliseconds of fade at each end, so a sound starts and stops without a click."""
    n = int(seconds * RATE)
    for i in range(min(n, len(samples))):
        samples[i] *= i / n
        samples[-1 - i] *= i / n
    return samples

def lowpass(samples, cutoff):
    """One-pole low-pass, enough to turn white noise into a hiss or a rumble."""
    a = 1.0 - math.exp(-2.0 * math.pi * cutoff / RATE)
    out, y = [], 0.0
    for s in samples:
        y += a * (s - y)
        out.append(y)
    return out

def pluck(frequency, seconds, decay, partials=((1, 1.0), (2, 0.35), (3, 0.12))):
    """A struck tone: a few harmonics under an exponential decay."""
    n = int(seconds * RATE)
    return [sum(level * math.sin(2 * math.pi * frequency * k * i / RATE) for k, level in partials)
            * math.exp(-i / (decay * RATE)) for i in range(n)]

def mix_into(target, source, at_seconds, gain=1.0):
    start = int(at_seconds * RATE)
    for i, s in enumerate(source):
        if start + i < len(target):
            target[start + i] += s * gain

# A filled trade: two notes rising a fifth, bright and short, on the UI bus.
filled = [0.0] * int(0.45 * RATE)
mix_into(filled, pluck(659.26, 0.3, 0.08), 0.0)
mix_into(filled, pluck(987.77, 0.35, 0.10), 0.09)
write(os.path.join(ROOT, 'ui', 'trade-filled.wav'), 1, fade_ends(normalise(filled, 0.7)))

# A refused trade: two low notes falling a semitone, buzzier (odd harmonics) and duller.
odd = ((1, 1.0), (3, 0.33), (5, 0.2), (7, 0.14))
refused = [0.0] * int(0.4 * RATE)
mix_into(refused, pluck(233.08, 0.16, 0.06, odd), 0.0)
mix_into(refused, pluck(220.00, 0.24, 0.08, odd), 0.14)
write(os.path.join(ROOT, 'ui', 'trade-refused.wav'), 1,
      fade_ends(normalise(lowpass(refused, 2400), 0.6)))

def clang(seconds, base):
    """A struck metal plate: inharmonic partials, each ringing for its own time."""
    n = int(seconds * RATE)
    modes = ((1.0, 1.0, 0.35), (2.76, 0.5, 0.22), (5.40, 0.3, 0.12), (8.93, 0.15, 0.07))
    return [sum(level * math.sin(2 * math.pi * base * ratio * i / RATE) * math.exp(-i / (ring * RATE))
                for ratio, level, ring in modes) for i in range(n)]

def noise(seconds):
    return [random.uniform(-1.0, 1.0) for _ in range(int(seconds * RATE))]

# Docking: the clamps close. A falling thump, a burst of rumble, and the clamp ringing.
docked = [0.0] * int(1.1 * RATE)
thump = [math.sin(2 * math.pi * (70 - 30 * i / RATE) * i / RATE) * math.exp(-i / (0.12 * RATE))
         for i in range(int(0.5 * RATE))]
mix_into(docked, thump, 0.0, 1.0)
rumble = [s * math.exp(-i / (0.08 * RATE)) for i, s in enumerate(lowpass(noise(0.4), 300))]
mix_into(docked, normalise(rumble, 0.8), 0.0)
mix_into(docked, clang(1.0, 410.0), 0.02, 0.45)
mix_into(docked, clang(0.8, 433.0), 0.11, 0.3)
write(os.path.join(ROOT, 'effects', 'docked.wav'), 1, fade_ends(normalise(docked, 0.8)))

# Undocking: the clamps let go with a clank, and air hisses out of the seal as the ship pulls away.
undocked = [0.0] * int(1.6 * RATE)
mix_into(undocked, clang(0.6, 520.0), 0.0, 0.5)
hiss_length = 1.4
hiss = lowpass(noise(hiss_length), 3500)
hiss = [s * min(1.0, i / (0.15 * RATE)) * math.exp(-i / (0.5 * RATE)) for i, s in enumerate(hiss)]
mix_into(undocked, normalise(hiss, 0.6), 0.08)
write(os.path.join(ROOT, 'effects', 'undocked.wav'), 1, fade_ends(normalise(undocked, 0.8)))

# Music: "Drift", a loop of slow pads over a held bass, with sparse bell notes that echo. The loop is
# rendered into a circular buffer, so what rings past the end comes in at the start and the loop
# seams without a gap. Am, Fmaj7, C, G, eight seconds each.
BAR = 8.0
LENGTH = int(4 * BAR * RATE)
left = [0.0] * LENGTH
right = [0.0] * LENGTH

def add(buffer, start, samples, gain):
    for i, s in enumerate(samples):
        buffer[(start + i) % LENGTH] += s * gain

def midi(note):
    return 440.0 * 2 ** ((note - 69) / 12)

def pad(frequency, seconds, detune):
    """Two detuned sines under a slow swell, so a chord breathes rather than starts."""
    n = int(seconds * RATE)
    attack, release = 2.5 * RATE, 3.0 * RATE
    out = []
    for i in range(n):
        envelope = min(1.0, i / attack) * min(1.0, (n - i) / release)
        t = i / RATE
        out.append(envelope * (math.sin(2 * math.pi * frequency * t)
                               + 0.6 * math.sin(2 * math.pi * frequency * (1 + detune) * t)
                               + 0.15 * math.sin(2 * math.pi * frequency * 2 * t)))
    return out

chords = ((57, (69, 72, 76)), (53, (65, 69, 72, 76)), (48, (67, 72, 76)), (55, (67, 71, 74)))
for bar, (bass, notes) in enumerate(chords):
    start = int(bar * BAR * RATE)
    # Each chord lasts a little longer than its bar, so it fades under the next one.
    for k, note in enumerate(notes):
        tone = pad(midi(note), BAR + 3.0, 0.003 + 0.001 * k)
        pan = 0.3 + 0.4 * (k / max(1, len(notes) - 1))
        add(left, start, tone, 0.07 * (1 - pan))
        add(right, start, tone, 0.07 * pan)
    low = pad(midi(bass - 12), BAR + 3.0, 0.0015)
    add(left, start, low, 0.11)
    add(right, start, low, 0.11)

# Bells: a few notes of the chord in each bar, at seeded times, each echoing twice across the field.
for bar, (_, notes) in enumerate(chords):
    for _ in range(3):
        at = bar * BAR + random.uniform(0.5, BAR - 1.0)
        note = random.choice(notes) + 12
        bell = pluck(midi(note), 2.5, 0.6, ((1, 1.0), (2.01, 0.2), (3.98, 0.05)))
        pan = random.uniform(0.2, 0.8)
        for echo, (delay, gain) in enumerate(((0.0, 0.05), (0.375, 0.025), (0.75, 0.012))):
            side = pan if echo % 2 == 0 else 1 - pan
            start = int((at + delay) * RATE)
            add(left, start, bell, gain * (1 - side))
            add(right, start, bell, gain * side)

peak = max(max(abs(s) for s in left), max(abs(s) for s in right))
write('drift.wav', 2, [(l * 0.7 / peak, r * 0.7 / peak) for l, r in zip(left, right)])

# A station's hum, looped while the ship is near: a low drone of machinery, beating slowly, over a
# rumble of air handling. Four seconds, and every partial a whole number of cycles in them, so the
# loop seams; the rumble is filtered over two copies of its noise and the second kept, so the filter
# is already running where the loop starts again. Made last, so the sounds above draw the same noise
# from the seed as they did before it was added.
HUM = 4.0
n = int(HUM * RATE)
drone = [0.0] * n
for frequency, level in ((55.0, 1.0), (55.25, 0.6), (110.0, 0.5), (165.0, 0.25), (220.5, 0.1)):
    assert abs(frequency * HUM - round(frequency * HUM)) < 1e-9
    for i in range(n):
        drone[i] += level * math.sin(2 * math.pi * frequency * i / RATE)
air = noise(HUM)
air = lowpass(air + air, 180)[n:]
hum = [d + 2.5 * a for d, a in zip(drone, normalise(air, 0.25))]
write(os.path.join(ROOT, 'effects', 'station-hum.wav'), 1, normalise(hum, 0.5))

print('Wrote the effects to', os.path.normpath(ROOT), 'and drift.wav here; encode it with flac.')

# A test line of dialogue: three hummed syllables, louder as the face's clip of its name, hail, opens
# the jaw (source/test/test_meshes.cpp, kLineJaw).
syllables = [0.0] * int(1.2 * RATE)
for at, pitch in ((0.0, 150.0), (0.4, 170.0), (0.8, 130.0)):
    n = int(0.4 * RATE)
    mix_into(syllables, [math.sin(math.pi * i / n) * sum(
        level * math.sin(2 * math.pi * pitch * k * i / RATE)
        for k, level in ((1, 1.0), (2, 0.6), (3, 0.5), (4, 0.3), (5, 0.2))) for i in range(n)], at)
write(os.path.join(ROOT, 'voice', 'hail.wav'), 1, fade_ends(normalise(syllables, 0.7)))

# The ground sample's rover (source/samples/ground/assets/defs/driven-sounds/rover.yaml): its engine at
# idle, a low uneven throb, and driven, a buzz of gears over it, each a two-second loop that seams as the
# hum does: every partial a whole number of cycles, and the noise filtered over two copies of itself.
GROUND = os.path.join(ROOT, '..', '..', '..', 'samples', 'ground', 'assets', 'audio')
ENGINE = 2.0

def engine(partials, rumble, cutoff, peak):
    n = int(ENGINE * RATE)
    for frequency, _ in partials:
        assert abs(frequency * ENGINE - round(frequency * ENGINE)) < 1e-9
    tone = [sum(level * math.sin(2 * math.pi * frequency * i / RATE) for frequency, level in partials)
            for i in range(n)]
    air = noise(ENGINE)
    air = normalise(lowpass(air + air, cutoff)[n:], rumble)
    return normalise([t + a for t, a in zip(tone, air)], peak)

write(os.path.join(GROUND, 'effects', 'rover-idle.wav'), 1, engine(
    ((36.0, 1.0), (36.5, 0.5), (72.0, 0.6), (108.0, 0.35), (145.0, 0.2)), 0.5, 250, 0.6))
write(os.path.join(GROUND, 'effects', 'rover-drive.wav'), 1, engine(
    [(110.0 * k, 1.0 / k) for k in range(1, 13)] + [(110.5, 0.4), (331.5, 0.2)], 0.6, 1800, 0.6))

# The ground sample's walker's steps (source/samples/ground/assets/defs/sounds), three of each so that
# none need follow itself: a dull tap for any surface, a duller, longer one with grit in it for earth, a
# ringing one for the steps' metal, a soft brush for grass, a crunch of stones for gravel and a hard, short
# one for rock.
STEP = 0.25

def step(thump, grit, cutoff, decay, ring=None):
    n = int(STEP * RATE)
    heel = [thump * math.sin(2 * math.pi * 95 * i / RATE) * math.exp(-i / (0.02 * RATE)) for i in range(n)]
    sole = normalise(lowpass(noise(STEP), cutoff), grit)
    out = [h + s * math.exp(-i / (decay * RATE)) for i, (h, s) in enumerate(zip(heel, sole))]
    if ring:
        mix_into(out, clang(STEP, ring), 0.004, 0.35)
    return fade_ends(normalise(out, 0.6), 0.002)

for take, turn in enumerate((1.0, 1.12, 0.91), start=1):
    for surface, sound in (('common', step(1.0, 0.5, 1200 * turn, 0.03)),
                           ('earth', step(0.8, 0.9, 600 * turn, 0.06)),
                           ('metal', step(0.6, 0.4, 2600 * turn, 0.02, 320.0 * turn))):
        write(os.path.join(GROUND, 'effects', f'step-{surface}-{take}.wav'), 1, sound)

def crunch(turn):
    """Stones that shift under the sole: a couple of dozen clicks, crowded at its start, over a step's own."""
    out = step(0.7, 0.7, 2200 * turn, 0.05)
    for _ in range(24):
        stone = noise(0.012)
        low = lowpass(stone, random.uniform(900, 2600) * turn)
        stone = [(s - l) * math.exp(-i / (0.0025 * RATE)) for i, (s, l) in enumerate(zip(stone, low))]
        at = 0.14 * random.random() ** 1.6
        mix_into(out, normalise(stone, 1.0), at, random.uniform(0.1, 0.5) * (1.0 - at / 0.2))
    return fade_ends(normalise(out, 0.6), 0.002)

def terrain_steps():
    return [(f'step-{surface}-{take}.wav', sound)
            for take, turn in enumerate((1.0, 1.12, 0.91), start=1)
            for surface, sound in (('grass', step(0.5, 1.0, 1500 * turn, 0.09)),
                                   ('gravel', crunch(turn)),
                                   ('rock', step(0.9, 0.6, 3200 * turn, 0.018)))]

# The grass, gravel and rock steps and the hall's lamps below were each made from the seed as it stands
# here, so the generator is wound back for the hall; the clap was made after the draws of both.
before_terrain = random.getstate()
for name, sound in terrain_steps():
    write(os.path.join(GROUND, 'effects', name), 1, sound)
random.setstate(before_terrain)
print('Wrote the rover\'s engine and the walker\'s steps to', os.path.normpath(GROUND))

# The hall of the test content (source/test/content/scene/hall.yaml): its lamps thrown on a bank at a time by
# a contactor, and the tube of the last that fails. Made larger than life, as a film's are.

def highpass(samples, cutoff):
    return [s - low for s, low in zip(samples, lowpass(samples, cutoff))]

def reverb(samples, seconds, damp):
    """A hall's tail: echoes that come round (Schroeder's combs, 1962), duller each time, spread by two allpasses."""
    out = [0.0] * len(samples)
    a = 1.0 - math.exp(-2.0 * math.pi * damp / RATE)
    for delay in (1687, 1913, 2087, 2311, 2593, 2801):
        gain = 10.0 ** (-3.0 * delay / (seconds * RATE))
        line, low = [0.0] * delay, 0.0
        for i, s in enumerate(samples):
            low += a * (line[i % delay] - low)
            out[i] += line[i % delay]
            line[i % delay] = s + low * gain
    for delay, gain in ((241, 0.7), (83, 0.7)):
        line = [0.0] * delay
        for i, s in enumerate(out):
            kept = line[i % delay]
            line[i % delay] = s + kept * gain
            out[i] = kept - line[i % delay] * gain
    return out

def clunk(turn):
    """Two blows of a heavy contactor, the armature's and then the frame's, and the hall they ring in."""
    out = [0.0] * int(3.2 * RATE)
    for at, weight in ((0.0, 0.6), (0.045, 1.0)):
        n = int(0.9 * RATE)
        blow, phase = [], 0.0
        for i in range(n):
            phase += 2 * math.pi * turn * (44.0 + 70.0 * math.exp(-i / (0.03 * RATE))) / RATE
            blow.append(math.sin(phase) * math.exp(-i / (0.2 * RATE)))
        mix_into(out, blow, at, 1.1 * weight)
        slap = [s * math.exp(-i / (0.018 * RATE)) for i, s in enumerate(lowpass(noise(0.15), 2400))]
        mix_into(out, normalise(slap, 1.0), at, 0.7 * weight)
        tick = [s * math.exp(-i / (0.003 * RATE)) for i, s in enumerate(highpass(noise(0.03), 3000))]
        mix_into(out, normalise(tick, 1.0), at, 0.5 * weight)
        mix_into(out, clang(0.9, 172.0 * turn), at, 0.28 * weight)
        mix_into(out, clang(0.6, 437.0 * turn), at + 0.002, 0.12 * weight)
    dry = [math.tanh(1.6 * s) for s in out]
    tail = reverb(dry, 2.6, 2600)
    return fade_ends(normalise([d + 0.11 * t for d, t in zip(dry, tail)], 0.95), 0.0005)

for take, turn in enumerate((1.0, 0.93, 1.06, 0.88), start=1):
    write(os.path.join(ROOT, 'effects', f'lamp-clunk-{take}.wav'), 1, clunk(turn))

# The tube's buzz, twice the mains' 50 Hz with every harmonic to the top of hearing's middle, each cycle of
# another strength so its edge is rough, under a fizz that comes with each cycle; and its steady hum. Loops that
# seam as the engine's do. What crackles is no part of them: the light's own arcs are heard by the sounds below.
MAINS = 100
BUZZ = 2.0

def tube(partials, rough, fizz, peak):
    n, cycle = int(BUZZ * RATE), RATE // MAINS
    strengths = [1.0 - rough * random.random() for _ in range(int(BUZZ * MAINS))]
    hiss = noise(BUZZ)
    hiss = normalise(highpass(hiss + hiss, 2500)[n:], fizz) if fizz else [0.0] * n
    wave_of = [sum(level * math.sin(2 * math.pi * k * i / cycle) for k, level in partials) for i in range(cycle)]
    out = []
    for i in range(n):
        at, along = i // cycle, (i % cycle) / cycle
        strength = strengths[at] + (strengths[(at + 1) % len(strengths)] - strengths[at]) * along
        out.append(strength * (wave_of[i % cycle] + hiss[i] * math.sin(math.pi * along) ** 6))
    return normalise(out, peak)

write(os.path.join(ROOT, 'effects', 'tube-buzz.wav'), 1,
      tube([(k, 1.0 / k ** 0.75) for k in range(1, 60)], 0.6, 2.2, 0.8))
write(os.path.join(ROOT, 'effects', 'tube-hum.wav'), 1,
      tube(((1, 1.0), (2, 0.5), (3, 0.3), (4, 0.12), (6, 0.06)), 0.0, 0.0, 0.5))

def arc(seconds, high, low, weight, crackles):
    """A discharge: a crack, a tone that falls as it dies, and the spits after it."""
    out = [0.0] * int((seconds + 0.9) * RATE)
    body, phase = [], 0.0
    for i in range(int(seconds * RATE)):
        phase += (low + (high - low) * math.exp(-i / (0.045 * RATE))) / RATE
        rasp = 1.0 if phase % 1.0 < 0.5 else -1.0
        body.append(rasp * (0.5 + 0.5 * random.random()) * math.exp(-i / (0.3 * seconds * RATE)))
    mix_into(out, body, 0.0, 0.5)
    crack = [s * math.exp(-i / (0.006 * RATE)) for i, s in enumerate(noise(0.05))]
    mix_into(out, crack, 0.0, 1.0)
    for _ in range(crackles):
        spit = [s * math.exp(-i / (0.0015 * RATE)) for i, s in enumerate(highpass(noise(0.012), 2000))]
        mix_into(out, spit, random.uniform(0.02, seconds * 1.6), random.uniform(0.3, 0.9))
    thud = [math.sin(2 * math.pi * 74 * i / RATE) * math.exp(-i / (0.05 * RATE)) for i in range(int(0.3 * RATE))]
    mix_into(out, thud, 0.0, weight)
    return out

def tink(turn):
    """The glass of the tube, struck."""
    n = int(0.5 * RATE)
    return [sum(level * math.sin(2 * math.pi * hertz * turn * i / RATE) * math.exp(-i / (ring * RATE))
                for hertz, level, ring in ((2870.0, 1.0, 0.09), (4710.0, 0.6, 0.06), (7650.0, 0.35, 0.03)))
            for i in range(n)]

for take, turn in enumerate((1.0, 1.17, 0.86), start=1):
    strike = arc(0.22, 3400.0 * turn, 180.0, 0.9, 9)
    mix_into(strike, tink(turn), 0.003, 0.35)
    wet = reverb(strike, 1.1, 5000)
    write(os.path.join(ROOT, 'effects', f'tube-strike-{take}.wav'), 1,
          fade_ends(normalise([d + 0.05 * w for d, w in zip(strike, wet)], 0.9), 0.0005))
    crackle = arc(0.05, 5200.0 * turn, 900.0, 0.0, 5)
    wet = reverb(crackle, 0.7, 6000)
    write(os.path.join(ROOT, 'effects', f'tube-crackle-{take}.wav'), 1,
          fade_ends(normalise([d + 0.04 * w for d, w in zip(crackle, wet)], 0.7), 0.0005))
print('Wrote the hall\'s lamps and its tube to', os.path.normpath(ROOT))
terrain_steps()  # for its draws alone, which the clap's noise follows

# A clap of the hands (defs/sounds/clap.yaml, the ground sample's and the test content's), to hear a room by: two palms that
# do not quite meet at once, dry, with some body under the crack.
clap = [0.0] * int(0.12 * RATE)
for at, weight, fall in ((0.0, 0.5, 0.0015), (0.007, 0.6, 0.002), (0.013, 1.0, 0.009)):
    palm = [s * math.exp(-i / (fall * RATE)) for i, s in enumerate(highpass(lowpass(noise(0.09), 3200), 500))]
    mix_into(clap, normalise(palm, 1.0), at, weight)
clap = fade_ends(normalise(clap, 0.9), 0.0005)
for content in (GROUND, ROOT):
    write(os.path.join(content, 'effects', 'clap.wav'), 1, clap)
    print('Wrote the clap to', os.path.normpath(content))

# Four bars at 120 of drums over two held chords, mono, for the sound lab's music to be heard at another tempo by: what is
# struck and what is held each show what a change of tempo does to them. It is written to the current directory, and encoded with
#
#   flac --best --force --silent -o source/samples/sound-lab/assets/audio/lab/drums-and-chord.flac drums-and-chord.wav
CROTCHET = 0.5
drums = [0.0] * int(16 * CROTCHET * RATE)
kick = [math.sin(2 * math.pi * (48 * i / RATE + 3.3 * (1 - math.exp(-i / (0.03 * RATE))))) * math.exp(-i / (0.12 * RATE))
        for i in range(int(0.35 * RATE))]
mix_into(kick, [s * math.exp(-i / 40) for i, s in enumerate(noise(0.004))], 0.0, 0.3)
snare = [0.8 * s * math.exp(-i / (0.07 * RATE)) + 0.5 * math.sin(2 * math.pi * 185 * i / RATE) * math.exp(-i / (0.05 * RATE))
         for i, s in enumerate(highpass(noise(0.25), 1200))]
hat = [s * math.exp(-i / (0.018 * RATE)) for i, s in enumerate(highpass(highpass(noise(0.08), 7000), 7000))]
for bar in range(4):
    for struck, gain, crotchets in ((kick, 0.7, (0, 1.5, 2)), (snare, 0.45, (1, 3)), (hat, 0.35, [k / 2 for k in range(8)])):
        for crotchet in crotchets:
            mix_into(drums, struck, (bar * 4 + crotchet) * CROTCHET, gain)
held = [0.0] * len(drums)
for bar, notes in ((0, (45, 57, 60, 64)), (2, (41, 57, 60, 65))):
    chord = [0.0] * (len(drums) // 2)
    for note in notes:
        for partial in range(1, 9):
            turn = 2 * math.pi * midi(note) * partial / RATE
            for i in range(len(chord)):
                chord[i] += math.sin(turn * i + partial) / partial ** 1.4
    mix_into(held, fade_ends(chord, 0.05), bar * 4 * CROTCHET, 1.0)
write('drums-and-chord.wav', 1,
      [d + h for d, h in zip(normalise(drums, 0.6), normalise(held, 0.25))])
print('Wrote drums-and-chord.wav here; encode it with flac.')

# A metronome's tick, for the sound lab: a wood block's knock, its attack the first sample.
tick = [sum(level * math.cos(2 * math.pi * hertz * i / RATE) * math.exp(-i / (ring * RATE))
            for hertz, level, ring in ((1900.0, 1.0, 0.006), (2950.0, 0.6, 0.004))) for i in range(int(0.05 * RATE))]
write(os.path.join(ROOT, '..', '..', '..', 'samples', 'sound-lab', 'assets', 'audio', 'lab', 'tick.wav'), 1,
      normalise(tick, 0.8))
print('Wrote the metronome\'s tick to the sound lab.')
