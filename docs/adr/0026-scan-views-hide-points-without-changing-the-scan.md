# 0026. Scan views hide points without changing the scan

- Status: Accepted
- Date: 2026-12-28

## Context

A scan can hold hundreds of millions of points in a `.gscloud` cache that several drawings share. Issue #1953 asks for
clips, class changes, stray points and thinning that can be undone, are saved with the drawing, and never touch the
scan. Snaps, extraction, surfaces and exports must all agree on which points are left.

## Decision

1. **A scan view is a list of rules, applied on read.** `pointcloud::ScanView` holds clips, painted class regions,
   hidden classes and a thinning spacing. `pointcloudcache::OpenCache` applies it to each octree leaf it reads, so every
   reader gets the same points and none can forget to ask. Cached point data is never rewritten.
2. **Rules are in cache coordinates.** They hold when the cloud is moved, rotated or scaled.
3. **Each change makes a new immutable `CadPointCloud`.** Undo keeps the old pointer. The renderer and open windows see
   a changed view as a changed pointer.
4. **Classes a command works out go in a class layer**: a `.gsclass` file beside the cache, one byte for each point. The
   drawing saves only its name. A file is written once under a new name and never changed, because undo and other
   drawings may still use the old one. Its name is random, so files of the same scan from two folders never clash.
5. **Hand-painted classes stay in the drawing** as regions, in the order painted. A class layer written later has them
   in it; the drawing keeps the regions (`layerEdits`) for when that file is missing.
6. **Counts are measured where the preview cannot tell.** The preview is a sample of about two million points. It gives
   the share a clip or class leaves, but thinning is measured on a few full leaves, and a view too narrow for the
   sample gets its preview from the leaves.
7. **A sample and the scan agree on thinning.** Each point has a number worked out from its coordinates alone
   (`pointcloud::PointPriority`). The preview samples the points with the lowest numbers, and thinning keeps the lowest
   in each cube, so a point that thinning leaves in the preview is always one it leaves in the scan.
8. **A preview that no longer fits is read again in the background** (`CadPointCloud::sampleStale`): after its class file
   was lost, its cache rebuilt, a sample from before point 7 thinned, or a search for the few points left of a very
   large scan cut short. It is not an undo step, and it happens on a locked layer too: it corrects what is drawn and
   edits nothing.

## Consequences

- A clip costs nothing up front, whatever the size of the scan. Each leaf read costs a little more with every rule.
- Unused `.gsclass` files stay on disk: no drawing can know that another has stopped using one.
- A missing `.gsclass` file falls back to the classes the scan came with and the painted regions, for good, and the drawing says so when it opens.
- Every class can be hidden, which leaves a cloud with nothing to draw. A clip that would leave nothing is refused.
- Thinning is worked out leaf by leaf, so two points either side of a leaf boundary can be closer than the spacing.
- A LAS or LAZ cache built before this change has no classes and is rebuilt when the scan is next attached.
