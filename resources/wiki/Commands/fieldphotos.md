# FIELDPHOTOS — Field Photos Linked to Survey Points

**Aliases:** `PHOTOS`, `POINTPHOTOS`, `ATTACHPHOTOS`  
**Ribbon:** Survey → Field-to-Finish → **Field Photos**

Links field crew photos to survey points so office reviewers can inspect manhole lids, monuments, fence corners, and trees directly from model space.

## Matching workflow
1. Run `FIELDPHOTOS` and click **Choose Photo Folder…** or **Add Photo Files…**.
2. GoSurvey matches each photo in priority order:
   - **Filename match (first):** Extracts the point number from patterns such as `214.jpg`, `PT214_2.jpg`, `P-214.jpg`, `Point_214_lid.png`, or `MH_214.jpg` while ignoring standard camera sequences (`IMG_0001.jpg`, `DSC_0012.jpg`, `PXL_20261228_143022.jpg`).
   - **EXIF GPS proximity match:** Converts EXIF WGS84 GPS coordinates through the active drawing's coordinate system and matches the nearest survey point within the configurable **GPS match radius** (default `25 ft` / `8 m`). Close ties are flagged as **Ambiguous** with candidate points listed first for one-click selection.
   - **No coordinate system:** When no coordinate system is set on the drawing, EXIF GPS matching is skipped and GPS-only photos are listed as **Unmatched** with a banner prompting you to set a CRS or assign points manually.
3. Click **Attach Assigned Photos**. Each photo is copied into a self-contained `Photos/` subfolder (under the project root for project drawings, or beside the drawing for standalone drawings), deduplicated by content hash, and stored as a relative path (`Photos/214.jpg`).

## Viewing & packaging
- **Viewport camera badge:** Points with linked photos display a camera badge (with a count when multiple photos are attached).
- **Hover thumbnail:** Hovering over a point or its camera badge displays a thumbnail preview card with filename, EXIF capture timestamp, and photo count.
- **Built-in lightbox:** Click any camera badge (or the thumbnail in the **Properties** panel) to open the full-resolution photo viewer with prev/next navigation, EXIF metadata, editable captions, reassign, and remove controls.
- **Projects:** Copied `Photos/` files are tracked with the project and bundled automatically in **Share Project (`PACKPROJECT`)** and available in **Create Turnover (`TURNOVER`)**.
