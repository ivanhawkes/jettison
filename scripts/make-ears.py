#!/usr/bin/env python3
# Rebuilds assets/audio/ears, what each of a few heads and its ears make of a sound from each side, for
# whoever listens with headphones (docs/audio.md, "Headphones"), from the archives of the SADIE II
# database's subjects named in HEADS. Its terms, and what is changed of it here, are in
# assets/audio/ears/ears-Apache-2.0.txt. The archives are read and never unpacked:
#
#   for s in D1 H3 H7 H10; do curl -L -o $s.zip "https://zenodo.org/records/12092466/files/$s.zip?download=1"; done
#   python3 -I scripts/make-ears.py <the folder they are in>
#
# A file is what Acoustics::Ears reads: for each elevation from -90 degrees, and for each azimuth from
# straight ahead round by the left, how late the left ear hears a sound and the taps of its filter, 16-bit
# little-endian numbers. The right ear's are those of the mirrored side.
import hashlib, os, sys, zipfile

import numpy as np

# By the names Audio::kHeads has: the dummy head, a Neumann KU100, and three of the 18 people, by how late
# the far ear hears a sound at the side: the soonest but one, one in the middle, and one of the latest.
HEADS = {
    'dummy': ('D1', '468f0fce29c2f5880627c571b73e64c3'),
    'small': ('H10', '02870ec8bb9c7d29a2dd4c2a87cbb758'),
    'middle': ('H7', 'c3acfad521c30f03723cddc88e86e993'),
    'large': ('H3', '73e6a2a011ef3634576bfb90561e97ee'),
}
FOLDER = '{0}/{0}_HRIR_WAV/48K_24bit/'
RATE = 48000

# As Acoustics::Ears has them. 64 taps are within 0.3 dB of the measured 512, rms by thirds of an octave,
# and 1.2 at most.
TAPS = 64
AZIMUTHS = 72
ELEVATIONS = 13
TAP_SCALE = 2 ** 13
DELAY_SCALE = 2 ** 9
MOST_DELAY = 40

# The taps at the end that are faded out, the length of the transforms, how finely a time is told, and by
# which pitches when a sound comes, and how far apart it comes to the two ears. That is by the lows, which a
# sound's side is told by: by all up to 8 kHz the two ears were up to 36 microseconds wrong on the horizon,
# and by the lows they are up to 9.
FADED = 16
LENGTH = 2048
FINER = 64
TIMED_HERTZ = (0, 8000)
APART_HERTZ = (200, 1000)

def read_wav(data):
    """A 24-bit stereo WAV at RATE, as an array of frames by two channels."""
    assert data[:4] == b'RIFF' and data[8:12] == b'WAVE'
    at = 12
    chunks = {}
    while at + 8 <= len(data):
        size = int.from_bytes(data[at + 4:at + 8], 'little')
        chunks[data[at:at + 4]] = data[at + 8:at + 8 + size]
        at += 8 + size + size % 2
    form = chunks[b'fmt ']
    assert [int.from_bytes(form[a:b], 'little') for a, b in ((2, 4), (4, 8), (14, 16))] == [2, RATE, 24]
    raw = np.frombuffer(chunks[b'data'], np.uint8).reshape(-1, 3).astype(np.int32)
    whole = raw[:, 0] | raw[:, 1] << 8 | (raw[:, 2] ^ 0x80) - 0x80 << 16
    return whole.reshape(-1, 2) / 2 ** 23

def minimum_phase(magnitude):
    """The shortest filter of a magnitude, which starts at once."""
    cepstrum = np.fft.irfft(np.log(magnitude))
    cepstrum[1:LENGTH // 2] *= 2
    cepstrum[LENGTH // 2 + 1:] = 0
    return np.fft.irfft(np.exp(np.fft.rfft(cepstrum)))

def later(response, than, hertz):
    """How many frames later one comes than another: where, by those pitches, they are most alike."""
    alike = np.fft.rfft(response, LENGTH) * np.conj(np.fft.rfft(than, LENGTH))
    pitches = np.fft.rfftfreq(LENGTH, 1 / RATE)
    alike[(pitches < hertz[0]) | (pitches >= hertz[1])] = 0
    at = np.argmax(np.fft.irfft(alike, LENGTH * FINER))
    return (at if at < LENGTH * FINER // 2 else at - LENGTH * FINER) / FINER

def make(archive, folder):
    """The numbers of one head's file."""
    delays = np.zeros((ELEVATIONS, AZIMUTHS))
    magnitudes = np.zeros((ELEVATIONS, AZIMUTHS, LENGTH // 2 + 1))
    weights = np.zeros((ELEVATIONS, AZIMUTHS))
    apart = np.zeros((ELEVATIONS, AZIMUTHS))
    with zipfile.ZipFile(archive) as files:
        there = set(files.namelist())

        def path(azimuth, elevation):
            return folder + f'azi_{azimuth % 360:.1f}_ele_{elevation:.1f}'.replace('.', ',') + '.wav'

        def measured(azimuth, elevation, ear):
            both = read_wav(files.read(path(azimuth, elevation)))
            magnitude = np.abs(np.fft.rfft(both[:, ear], LENGTH)) + 1e-6
            when = later(both[:, ear], minimum_phase(magnitude), TIMED_HERTZ)
            return when, magnitude, later(both[:, ear], both[:, 1 - ear], APART_HERTZ)

        missing = []
        for row in range(ELEVATIONS):
            elevation = -90 + row * 180 // (ELEVATIONS - 1)
            pole = abs(elevation) == 90
            edges = np.radians(np.clip([elevation - 7.5, elevation + 7.5], -90, 90))
            weights[row] = np.diff(np.sin(edges))[0]
            for column in range(AZIMUTHS):
                # Straight up and down have no azimuth, and the head's two sides are made one.
                azimuth = 0 if pole else column * 360 // AZIMUTHS
                if not {path(azimuth, elevation), path(-azimuth, elevation)} <= there:
                    missing.append((row, column))
                    continue
                ears = [measured(azimuth, elevation, 0), measured(-azimuth, elevation, 1)]
                delays[row, column] = np.mean([when for when, _, _ in ears])
                magnitudes[row, column] = np.sqrt(ears[0][1] * ears[1][1])
                apart[row, column] = np.mean([later for _, _, later in ears])

    # Some people were measured each 10 degrees round, and what is between is between.
    for row, column in missing:
        sides = [(row, column - 1), (row, (column + 1) % AZIMUTHS)]
        assert not set(sides) & set(missing)
        delays[row, column] = np.mean([delays[side] for side in sides])
        magnitudes[row, column] = np.sqrt(magnitudes[sides[0]] * magnitudes[sides[1]])
        apart[row, column] = np.mean([apart[side] for side in sides])

    # The two ears as far apart, filters and delays together, as they were measured.
    for row in range(ELEVATIONS):
        for near in range(1, AZIMUTHS // 2):
            far = AZIMUTHS - near
            filters = [minimum_phase(magnitudes[row, column]) for column in (far, near)]
            half = (apart[row, far] - later(*filters, APART_HERTZ)) / 2
            middle = (delays[row, near] + delays[row, far]) / 2
            delays[row, near], delays[row, far] = middle - half, middle + half

    # As loud, over all sides together, as the sound itself; and the nearest ear a frame late, so that a
    # time between two frames is read by those on both sides of it.
    power = np.average(np.mean(magnitudes ** 2, axis=2), weights=weights)
    delays += 1 - delays.min()
    assert delays.max() <= MOST_DELAY
    fade = np.ones(TAPS)
    fade[-FADED:] = np.cos(np.linspace(0, np.pi / 2, FADED + 1)[1:]) ** 2
    numbers = np.zeros((ELEVATIONS, AZIMUTHS, 1 + TAPS))
    numbers[:, :, 0] = delays * DELAY_SCALE
    for row in range(ELEVATIONS):
        for column in range(AZIMUTHS):
            taps = minimum_phase(magnitudes[row, column] / np.sqrt(power))[:TAPS] * fade
            numbers[row, column, 1:] = taps * TAP_SCALE
    numbers = np.round(numbers)
    assert np.abs(numbers).max() < 2 ** 15
    return numbers

def main(archives):
    out = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets', 'audio', 'ears')
    for name, (subject, digest) in HEADS.items():
        archive = os.path.join(archives, f'{subject}.zip')
        with open(archive, 'rb') as file:
            if hashlib.file_digest(file, 'md5').hexdigest() != digest:
                sys.exit(f'{archive} is not the one this was made for')
        numbers = make(archive, FOLDER.format(subject))
        path = os.path.normpath(os.path.join(out, f'{name}.bin'))
        with open(path, 'wb') as file:
            file.write(numbers.astype('<i2').tobytes())
        print(f'{path}: {os.path.getsize(path)} bytes, {numbers[:, :, 0].max() / DELAY_SCALE:.1f} frames at most')

if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit('make-ears.py <the folder D1.zip, H3.zip, H7.zip and H10.zip are in>')
    main(sys.argv[1])
