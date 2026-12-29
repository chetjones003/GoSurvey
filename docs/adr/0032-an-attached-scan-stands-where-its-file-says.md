# 0032. An attached scan stands where its file says, in the units of the drawing

- Status: Accepted
- Date: 2026-12-29

## Context

A real E57 landed in meters in a drawing in feet, without the position its file gives, and files with several setups had them on top of each
other (issue #1986). A large scan is only read once: its points are kept in a `.gscloud` cache beside the file, which other drawings share.

## Decision

1. **The setups of an E57 are put together when the cache is written**, in the frame of the first setup and in meters. This replaces the choice of
   ADR 042 to leave each as it is in the file.
2. **Where the first setup stands and the units go into the placement of the cloud in the drawing**, not into the cache. The cache stays the
   same for a drawing in feet and one in meters, and its numbers stay small.
3. **Such a cache has a name of its own**, `<file>.gscloud.setups.gscloud`, when the setups of the file stand apart. The older one at
   `<file>.gscloud`, with the setups on top of each other, is neither used for a new attachment nor written over. Files with a single setup keep
   the name and the cache they have.
4. **A cloud that is already in a drawing is not moved, and keeps the cache it was read from.** Work may have been drawn on it. The drawing says
   so when it is opened and its setups are on top of each other.
5. **Only E57 is scaled.** The standard says it is in meters. PTS, PTX and LAS files do not reliably say what they are in.
6. **The first thing in a drawing sets its origin and the view**, as the first typed point does, but not before a command that holds points has ended.

## Consequences

- The same E57 attached before and after stands in two places. The old one has to be erased, and its cache can then be deleted.
- An error between setups is in the cache. One setup cannot be moved by itself.
