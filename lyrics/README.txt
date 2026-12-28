Your own timed lyrics for StereoForge karaoke (TV menu KARAOKE > Lyrics from: ONLINE + FILES).

Put .lrc files here, named "Artist - Song.lrc" or with [ar:] and [ti:] lines inside.
When one matches the song playing, it comes first in Lyrics version, ahead of LRCLIB.
StereoForge never downloads or bundles lyrics files; LRCLIB is read at play time.


karaoke_songs.txt (beside StereoForge.exe)
-------------------------------------------
With KARAOKE > Remember songs on, each song's settings are kept, one song per line, columns
separated by tabs:

  1. Song       the song's name as StereoForge reads it from the player's window title
                (the "- YouTube - Google Chrome" part and a "(3) " notification count removed)
  2. Mic        mic volume, 0.00 to 1.50 (1.00 = as recorded)
  3. Echo       0 off, 1 small room, 2 hall, 3 big hall
  4. Music      the player's own volume, 0.00 to 1.00; a negative number means "leave it as it is"
  5. Timing     lyrics timing offset in seconds, -30.00 to +30.00 (KARAOKE > Lyrics timing, 0.25 s
                steps). Positive shows each line earlier, negative later: -5.00 or -2.00 holds the
                lines back 5 or 2 seconds, for a music video with a longer intro than the record.

Older files with only four columns load with a timing of 0. You can edit the file by hand while
StereoForge is closed; delete a line to forget that song.
