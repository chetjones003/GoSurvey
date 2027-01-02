#include "io/src/CadPointCloudE57.hpp"
#include <GoSurvey/PointCloud/CacheStorage.hpp>

#include <E57SimpleData.h>
#include <E57SimpleReader.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <optional>
#include <unordered_map>

namespace pointcloud_e57 {

namespace {

/// Where the file says a scan stands, in meters.
pointcloud::Placement PlacementOf(const e57::RigidBodyTransform &pose) {
  pointcloud::Placement p;
  const auto &t = pose.translation;
  if (std::isfinite(t.x) && std::isfinite(t.y) && std::isfinite(t.z)) {
    p.origin[0] = t.x;
    p.origin[1] = t.y;
    p.origin[2] = t.z;
  }
  auto [w, x, y, z] = pose.rotation;
  const double length = std::sqrt(w * w + x * x + y * y + z * z);
  if (!std::isfinite(length) || !(length > 1e-9)) return p;  // no direction given
  w /= length, x /= length, y /= length, z /= length;
  const double axes[3][3] = {{1.0 - 2.0 * (y * y + z * z), 2.0 * (x * y + w * z), 2.0 * (x * z - w * y)},
                             {2.0 * (x * y - w * z), 1.0 - 2.0 * (x * x + z * z), 2.0 * (y * z + w * x)},
                             {2.0 * (x * z + w * y), 2.0 * (y * z - w * x), 1.0 - 2.0 * (x * x + y * y)}};
  std::copy_n(axes[0], 3, p.xAxis);
  std::copy_n(axes[1], 3, p.yAxis);
  std::copy_n(axes[2], 3, p.zAxis);
  return p;
}

/// \p pose as seen from \p first.
pointcloud::Placement Relative(const pointcloud::Placement &first, const pointcloud::Placement &pose) {
  pointcloud::Placement p;
  if (first == pose) return p;
  (void)first.toCache(pose.origin[0], pose.origin[1], pose.origin[2], p.origin);
  (void)first.directionToCache(pose.xAxis[0], pose.xAxis[1], pose.xAxis[2], p.xAxis);
  (void)first.directionToCache(pose.yAxis[0], pose.yAxis[1], pose.yAxis[2], p.yAxis);
  (void)first.directionToCache(pose.zAxis[0], pose.zAxis[1], pose.zAxis[2], p.zAxis);
  return p;
}

/// Streams one scan through `onChunk` in bounded-size pieces, moved by \p placed. The E57 read buffers are
/// sized to `chunkPointBudget`, not `header.pointCount`: `Data3DPointsData_t(header)` would allocate one for
/// every point in the scan up front. Points E57 itself marks invalid are skipped rather than stored as zeros,
/// which would be wrong coordinates, not missing ones (REQ-201).
///
/// Returns `false` (via `okOut`) if `onChunk` aborts the stream (its own error, e.g. a disk write
/// failure downstream) or a read fails; the caller distinguishes these by checking `*errorMessage`.
bool StreamScan(e57::Reader &reader, std::int64_t scanIndex, e57::Data3D &header,
                 const pointcloud::Placement &placed, std::int64_t chunkPointBudget,
                 const std::function<bool(const PointChunk &)> &onChunk,
                 std::string *errorMessage) {
  if (header.pointCount == 0) return true;

  const bool hasColor = header.pointFields.colorRedField && header.pointFields.colorGreenField &&
                        header.pointFields.colorBlueField;
  const bool hasIntensity = header.pointFields.intensityField;
  const bool hasCartesianInvalid = header.pointFields.cartesianInvalidStateField;
  const bool hasColorInvalid = header.pointFields.isColorInvalidField;
  const bool hasIntensityInvalid = header.pointFields.isIntensityInvalidField;

  const std::size_t bufCap = static_cast<std::size_t>(std::max<std::int64_t>(1, chunkPointBudget));
  std::vector<double> bx(bufCap), by(bufCap), bz(bufCap), bIntensity(hasIntensity ? bufCap : 0);
  std::vector<std::int8_t> bCartInvalid(hasCartesianInvalid ? bufCap : 0);
  std::vector<std::int8_t> bColorInvalid(hasColorInvalid ? bufCap : 0);
  std::vector<std::int8_t> bIntensityInvalid(hasIntensityInvalid ? bufCap : 0);
  std::vector<std::uint16_t> bRed(hasColor ? bufCap : 0), bGreen(hasColor ? bufCap : 0),
      bBlue(hasColor ? bufCap : 0);

  e57::Data3DPointsData_t<double> buffers;
  buffers.cartesianX = bx.data();
  buffers.cartesianY = by.data();
  buffers.cartesianZ = bz.data();
  if (hasCartesianInvalid) buffers.cartesianInvalidState = bCartInvalid.data();
  if (hasIntensity) buffers.intensity = bIntensity.data();
  if (hasIntensityInvalid) buffers.isIntensityInvalid = bIntensityInvalid.data();
  if (hasColor) {
    buffers.colorRed = bRed.data();
    buffers.colorGreen = bGreen.data();
    buffers.colorBlue = bBlue.data();
  }
  if (hasColorInvalid) buffers.isColorInvalid = bColorInvalid.data();

  e57::CompressedVectorReader vectorReader = reader.SetUpData3DPointsData(scanIndex, bufCap, buffers);

  PointChunk chunk;
  unsigned readCount = 0;
  bool aborted = false;
  while (!aborted && (readCount = vectorReader.read()) > 0) {
    for (unsigned i = 0; i < readCount; ++i) {
      const bool cartesianValid = !hasCartesianInvalid || bCartInvalid[i] == 0;
      if (!cartesianValid) continue;

      chunk.pointsXyz.push_back(bx[i]);
      chunk.pointsXyz.push_back(by[i]);
      chunk.pointsXyz.push_back(bz[i]);

      if (hasColor) {
        const bool colorValid = !hasColorInvalid || bColorInvalid[i] == 0;
        if (colorValid) {
          chunk.colorsRgb.push_back(static_cast<float>(bRed[i]) / 255.0f);
          chunk.colorsRgb.push_back(static_cast<float>(bGreen[i]) / 255.0f);
          chunk.colorsRgb.push_back(static_cast<float>(bBlue[i]) / 255.0f);
        } else {
          chunk.colorsRgb.insert(chunk.colorsRgb.end(), 3, 0.0f);
        }
      }
      if (hasIntensity) {
        const bool intensityValid = !hasIntensityInvalid || bIntensityInvalid[i] == 0;
        chunk.intensity.push_back(intensityValid ? static_cast<float>(bIntensity[i]) : 0.0f);
      }
    }
    if (!chunk.pointsXyz.empty()) {
      placed.mapToDrawing(chunk.pointsXyz);
      if (!onChunk(chunk)) {
        aborted = true;
        if (errorMessage) *errorMessage = "point-cloud cache build aborted mid-stream";
      }
      chunk.pointsXyz.clear();
      chunk.colorsRgb.clear();
      chunk.intensity.clear();
    }
  }
  vectorReader.close();
  return !aborted;
}

}  // namespace

std::int64_t QuickPointCountEstimate(const std::string &pathUtf8) {
  if (pathUtf8.empty()) return 0;
  try {
    e57::Reader reader(pathUtf8, e57::ReaderOptions{});
    if (!reader.IsOpen()) return 0;
    const std::int64_t scanCount = reader.GetData3DCount();
    std::int64_t total = 0;
    for (std::int64_t scan = 0; scan < scanCount; ++scan) {
      e57::Data3D header;
      if (reader.ReadData3D(scan, header)) total += static_cast<std::int64_t>(header.pointCount);
    }
    reader.Close();
    return total;
  } catch (...) {
    return 0;
  }
}

Setups ReadSetups(const std::string &pathUtf8, std::vector<Setup> *catalog) {
  Setups out;
  if (catalog) catalog->clear();
  if (pathUtf8.empty()) return out;
  try {
    if (catalog) out.sourceVersion = pointcloudcache::SourceScanVersion(pathUtf8, false);
    e57::Reader reader(pathUtf8, e57::ReaderOptions{});
    if (!reader.IsOpen()) return out;
    std::vector<Setup> entries;
    std::unordered_map<std::string, std::size_t> byGuid;
    const std::int64_t scanCount = reader.GetData3DCount();
    for (std::int64_t scan = 0; scan < scanCount; ++scan) {
      e57::Data3D header;
      if (!reader.ReadData3D(scan, header)) return {};
      const pointcloud::Placement placed = PlacementOf(header.pose);
      if (scan == 0)
        out.first = placed;
      else
        out.apart = out.apart || !(placed == out.first);
      if (catalog) {
        std::optional<pointcloud::Placement> scannerPose;
        const auto &p = header.pose.translation;
        if (e57::StructureNode(reader.GetRawData3D().get(scan)).isDefined("pose") &&
            std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z)) {
          scannerPose = Relative(out.first, placed);
        }
        if (!header.guid.empty()) byGuid.try_emplace(header.guid, entries.size());
        entries.push_back({scan + 1, header.name, scannerPose, {}});
      }
    }
    const std::int64_t imageCount = catalog ? reader.GetImage2DCount() : 0;
    if (!byGuid.empty() && imageCount > 0) {
      const auto images = reader.GetRawImages2D();
      for (std::int64_t i = 0; i < imageCount; ++i) {
        try {
          e57::Image2D image;
          if (!reader.ReadImage2D(i, image)) continue;
          const auto match = byGuid.find(image.associatedData3DGuid);
          if (match == byGuid.end()) continue;
          const bool panorama = image.sphericalRepresentation.jpegImageSize > 0 ||
                                image.sphericalRepresentation.pngImageSize > 0 ||
                                image.cylindricalRepresentation.jpegImageSize > 0 ||
                                image.cylindricalRepresentation.pngImageSize > 0;
          SetupImage item{i, image.guid, image.name, panorama, std::nullopt};
          const auto &p = image.pose.translation;
          if (panorama && e57::StructureNode(images.get(i)).isDefined("pose") &&
              std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z)) {
            item.panoramaPlacement = Relative(out.first, PlacementOf(image.pose));
          }
          entries[match->second].images.push_back(std::move(item));
        } catch (const e57::E57Exception &) {
          // An unreadable image header should not hide any of the scanner positions.
        }
      }
    }
    reader.Close();
    if (catalog) {
      if (out.sourceVersion != pointcloudcache::SourceScanVersion(pathUtf8, false)) return {};
      entries.erase(std::remove_if(entries.begin(), entries.end(), [](const Setup &setup) {
        return !setup.placement && std::none_of(setup.images.begin(), setup.images.end(),
            [](const SetupImage &image) { return image.panoramaPlacement.has_value(); });
      }), entries.end());
      *catalog = std::move(entries);
    }
    out.readable = true;
  } catch (...) {
    return {};
  }
  return out;
}

std::vector<std::uint8_t> ReadSetupImage(const std::string &pathUtf8, const SetupImage &image,
                                       std::uint64_t sourceVersion) {
  try {
    if (sourceVersion != 0 && sourceVersion != pointcloudcache::SourceScanVersion(pathUtf8, false)) return {};
    e57::Reader reader(pathUtf8, e57::ReaderOptions{});
    if (!reader.IsOpen() || image.index < 0 || image.index >= reader.GetImage2DCount()) return {};
    e57::Image2D header;
    if (!reader.ReadImage2D(image.index, header) || header.guid != image.guid) return {};
    e57::Image2DProjection projection;
    e57::Image2DType type, mask, visual;
    std::int64_t width = 0, height = 0, bytes = 0;
    if (!reader.GetImage2DSizes(image.index, projection, type, width, height, bytes, mask, visual) ||
        (type != e57::ImageJPEG && type != e57::ImagePNG) ||
        bytes <= 0 || bytes > 128 * 1024 * 1024)
      return {};
    std::vector<std::uint8_t> data(static_cast<std::size_t>(bytes));
    if (reader.ReadImage2DData(image.index, projection, type, data.data(), 0, bytes) != bytes) return {};
    return data;
  } catch (...) {
    return {};
  }
}

bool StreamE57File(const std::string &pathUtf8, std::int64_t chunkPointBudget,
                    const std::function<bool(const PointChunk &)> &onChunk,
                    std::string *errorMessage) {
  const auto fail = [&](const std::string &msg) {
    if (errorMessage) *errorMessage = msg;
    return false;
  };
  if (pathUtf8.empty()) return fail("E57 import: empty file path");

  try {
    e57::Reader reader(pathUtf8, e57::ReaderOptions{});
    if (!reader.IsOpen()) return fail("E57 import: could not open '" + pathUtf8 + "'");

    const std::int64_t scanCount = reader.GetData3DCount();
    if (scanCount <= 0) {
      reader.Close();
      return fail("E57 import: '" + pathUtf8 + "' contains no Data3D scans");
    }

    pointcloud::Placement first;
    for (std::int64_t scan = 0; scan < scanCount; ++scan) {
      e57::Data3D header;
      if (!reader.ReadData3D(scan, header)) {
        reader.Close();
        return fail("E57 import: '" + pathUtf8 + "' scan " + std::to_string(scan) +
                    " header unreadable");
      }
      const pointcloud::Placement placed = PlacementOf(header.pose);
      if (scan == 0) first = placed;
      if (!StreamScan(reader, scan, header, Relative(first, placed), chunkPointBudget, onChunk, errorMessage)) {
        reader.Close();
        return false;
      }
    }
    reader.Close();
    return true;
  } catch (const e57::E57Exception &ex) {
    return fail("E57 import: '" + pathUtf8 + "' " + std::string(ex.what()));
  } catch (const std::exception &ex) {
    return fail("E57 import: '" + pathUtf8 + "' " + std::string(ex.what()));
  }
}

ReadResult ReadE57File(const std::string &pathUtf8) {
  ReadResult out;
  std::string error;
  const bool ok = StreamE57File(
      pathUtf8, 1'000'000,
      [&](const PointChunk &chunk) {
        out.pointsXyz.insert(out.pointsXyz.end(), chunk.pointsXyz.begin(), chunk.pointsXyz.end());
        out.colorsRgb.insert(out.colorsRgb.end(), chunk.colorsRgb.begin(), chunk.colorsRgb.end());
        out.intensity.insert(out.intensity.end(), chunk.intensity.begin(), chunk.intensity.end());
        return true;
      },
      &error);
  if (ok && !out.pointsXyz.empty()) {
    out.ok = true;
    return out;
  }
  ReadResult failure;
  failure.errorMessage = ok ? "E57 import: '" + pathUtf8 + "' contains zero valid points" : error;
  return failure;
}

}  // namespace pointcloud_e57
