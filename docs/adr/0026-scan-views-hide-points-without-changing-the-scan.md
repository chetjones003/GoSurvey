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
   drawings may still use the old one. Hand-painted classes stay in the drawing as regions, in the order painted.

## Consequences

- A clip costs nothing up front, whatever the size of the scan. Each leaf read costs a little more with every rule.
- Unused `.gsclass` files stay on disk: no drawing can know that another has stopped using one.
- A missing `.gsclass` file falls back to the classes the scan came with, and the drawing says so when it opens.
- Thinning is worked out leaf by leaf, so two points either side of a leaf boundary can be closer than the spacing.
- A LAS or LAZ cache built before this change has no classes and is rebuilt when the scan is next attached.
