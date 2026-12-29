  // Members of AppCommandState (issue #1953). Included inside the struct, like the other *StateFields.hpp files.

  // Point Cloud tab settings, for the session. Lengths are in drawing units; 0 for one worked out when it is used.
  bool pointCloudClipKeepInside = true;  ///< a new clip keeps what is inside it, not outside
  int pointCloudPaintClass = 2;          ///< class POINTCLOUDCLASS gives (2: ground)
  double pointCloudStrayDistance = 0.0;
  int pointCloudStrayNeighbours = 10;    ///< a point with fewer others near it is stray
  double pointCloudThinSpacing = 0.1;    ///< last used by POINTCLOUDTHIN
  // Last used, in feet, as the next drawing may have other units.
  pointcloud::GroundSettings pointCloudGroundFeet{0.0, 0.0, 0.0};  ///< read with \ref PointCloudGroundSettings
  CadSurfaceScan pointCloudSurfaceFeet;    ///< settings only, read with \ref PointCloudSurfaceSettings
  double pointCloudGridSpacingFeet = 0.0;  ///< read with \ref PointCloudGridSpacing
  double pointCloudSliceThicknessFeet = 0.0;  ///< used last; 0 for the default
  ucs::Ucs pointCloudUcsBeforeSlice;          ///< to go back to when `PointCloudDisplaySettings::slice` ends
  bool pointCloudSquareUp = false;         ///< what is taken from a scan is squared up instead of drawn as scanned
  double pointCloudSquareTolerance = 3.0;  ///< degrees off that squaring up still puts right
  bool pointCloudPipeFlanges = true;       ///< pipes from a scan get the flanges found on them
  bool pointCloudFlangeNozzle = false;     ///< POINTCLOUDFLANGE makes nozzles
  bool pointCloudSteelEuropean = false;    ///< POINTCLOUDSTEEL looks in the European tables, not the AISC ones
  bool pointCloudFaceOutline = true;       ///< POINTCLOUDFACE draws the outline of a face
  bool pointCloudFaceMeet = true;          ///< and the lines where it meets the ones before it
  bool pointCloudEdgeStraight = false;     ///< POINTCLOUDEDGE draws long straights instead of every bend scanned
  double pointCloudEdgeWithin = 0.1;       ///< feet off that a straight may be
  enum class CurbLines : unsigned char { Both, Top, Bottom };
  CurbLines pointCloudEdgeLines = CurbLines::Both;  ///< which lines of a curb POINTCLOUDEDGE draws
  double pointCloudCompareToleranceFeet = 0.0;  ///< used last, as are the next three; 0 for the default
  double pointCloudCompareWithinFeet = 0.0;
  double pointCloudClashClearanceFeet = 0.0;
  double pointCloudClashOverlapFeet = 0.0;
  double pointCloudTankInterval = 1.0;              ///< feet between the heights of a volume table
  bool pointCloudPoleSolid = true;                  ///< POINTCLOUDPOLE draws what it found
  bool pointCloudPolePoint = true;                  ///< and puts a survey point at its foot
  std::array<std::string, 3> pointCloudPoleCodes;   ///< of that point, by `pointcloud::PoleKind`; empty for the default
  double pointCloudFitReachFeet = 0.0;              ///< how far off a scan is looked for on another; 0 for the default
  bool pointCloudFitLevel = true;                   ///< a scan that is fitted stays level

  /// A one-shot worker reading a scan, as \ref PointCloudImportAsync is. It touches only its own struct, and a Tick
  /// function reaps it.
  struct PointCloudJob {
    std::atomic<std::int64_t> pointsRead{0};
    std::atomic<std::int64_t> pointsToRead{0};
    std::atomic<bool> cancelRequested{false};
    std::atomic<bool> done{false};
    std::thread thread;

    [[nodiscard]] bool stopped() const { return cancelRequested.load(std::memory_order_acquire); }
    /// Asks the worker to stop and waits for it. Each job calls this in its own destructor, while what the worker uses
    /// is still there.
    void finishWorker() {
      cancelRequested.store(true, std::memory_order_release);
      if (thread.joinable()) thread.join();
    }
  };

  /// One POINTCLOUDSTRAY or POINTCLOUDGROUND run, reaped by \ref TickPointCloudClassify.
  struct PointCloudClassifyAsync : PointCloudJob {
    enum class Kind : std::uint8_t { Stray, Ground };
    struct Target {
      std::uint64_t entityId = 0;
      std::shared_ptr<const CadPointCloud> cloud;  ///< as it was when the run started
      // Results.
      std::string layer;  ///< the class file written
      std::vector<std::uint8_t> previewClasses, hiddenPreviewClasses;
      std::int64_t foundCount = 0;
      bool classesLost = false;  ///< the class file the cloud had was gone, so the preview's classes are not the scan's
      double distance = 0.0;  ///< Stray: used, drawing units
      std::string error;      ///< empty when it worked
    };
    Kind kind = Kind::Stray;
    std::vector<Target> targets;
    double distance = 0.0;  ///< Stray
    int neighbours = 0;     ///< Stray
    pointcloud::GroundSettings ground;  ///< Ground, drawing units

    ~PointCloudClassifyAsync() { finishWorker(); }
  };
  std::unique_ptr<PointCloudClassifyAsync> pointCloudClassifyAsync;

  /// Scans being read for the surfaces linked to them, reaped by \ref TickPointCloudSurfaces.
  struct PointCloudSurfaceAsync : PointCloudJob {
    struct Target {
      std::uint64_t surfaceId = 0;  ///< the surface being read again; 0 for a new one
      std::string name;
      CadSurfaceScan scan;  ///< the settings, and the points once they are read
      std::vector<std::shared_ptr<const CadPointCloud>> clouds;
      // Results.
      std::string report;  ///< how well the surface fits the scan
      std::string error;   ///< empty when it worked
    };
    std::vector<Target> targets;
    std::vector<std::uint64_t> rebuildToo;  ///< other surfaces to build again after these, in the same undo step
    double originX = 0.0, originY = 0.0;  ///< the document origin the points are relative to

    ~PointCloudSurfaceAsync() { finishWorker(); }
  };
  std::unique_ptr<PointCloudSurfaceAsync> pointCloudSurfaceAsync;

  /// One POINTCLOUDGRID run, reaped by \ref TickPointCloudGrid.
  struct PointCloudGridAsync : PointCloudJob {
    std::vector<std::shared_ptr<const CadPointCloud>> clouds;
    bool groundOnly = false;
    double spacing = 0.0;
    std::string description;
    double originX = 0.0, originY = 0.0;  ///< the document origin; grid lines are at whole spacings of world coordinates
    // Results.
    std::vector<double> points;  ///< drawing coordinates, x,y,z
    double averageOff = 0.0, worstOff = 0.0;  ///< from the grid lines' crossings, in plan
    std::string error;

    ~PointCloudGridAsync() { finishWorker(); }
  };
  std::unique_ptr<PointCloudGridAsync> pointCloudGridAsync;

  /// A shape being looked for in the scan, reaped by \ref TickScanShape.
  struct PointCloudShapeAsync : PointCloudJob {
    /// Gets the scan point clicked and what gives the points of the scan; returns what it found.
    using Finder = std::function<std::any(const ray3d::Vec3& at, const pointcloud::PointsNear& pointsNear)>;
    std::vector<std::shared_ptr<const CadPointCloud>> clouds;
    ray3d::Vec3 at;  ///< the scan point clicked, drawing coordinates
    // Results.
    std::any found;
    std::string error;

    ~PointCloudShapeAsync() { finishWorker(); }
  };
  std::unique_ptr<PointCloudShapeAsync> pointCloudShapeAsync;

  /// One POINTCLOUDCOMPARE or POINTCLOUDCLASH run, reaped by \ref TickPointCloudCompare.
  struct PointCloudCompareAsync : PointCloudJob {
    const char* verb = "";
    std::shared_ptr<ScanCheck> check;  ///< what to check, and then the result
    /// Shows the finished result.
    std::function<void(AppCommandState&, std::vector<std::string>& log)> take;
    int precision = 3;  ///< decimals in messages
    std::string error;

    ~PointCloudCompareAsync() { finishWorker(); }
  };
  std::unique_ptr<PointCloudCompareAsync> pointCloudCompareAsync;
  std::shared_ptr<ScanComparison> pointCloudComparison;  ///< of the active drawing, until it is ended
  std::shared_ptr<ScanClashes> pointCloudClashes;
  std::vector<double> pointCloudMark;  ///< the place one of them points out in the drawing, two points a segment
  PointCloudColorScheme pointCloudColorsBeforeComparison = PointCloudColorScheme::Rgb;
  std::optional<std::uint32_t> pointCloudChecksRevision;  ///< `cadGpuRevision` the two were last checked against

  /// A scan being laid on the others by POINTCLOUDFIT, reaped by \ref TickPointCloudFit.
  struct PointCloudFitAsync : PointCloudJob {
    std::vector<std::shared_ptr<const CadPointCloud>> clouds;  ///< the one to move, then those it is laid on
    pointcloud::RigidMove start;
    pointcloud::ScanFitSettings settings;
    double cube = 0.25;  ///< the finest pieces it is cut into
    // Results.
    pointcloud::ScanFit fit;
    std::string error;

    ~PointCloudFitAsync() { finishWorker(); }
  };
  std::unique_ptr<PointCloudFitAsync> pointCloudFitAsync;

  /// Previews being read again from their scans (`CadPointCloud::sampleStale`), started and reaped by
  /// \ref TickPointCloudRefresh.
  struct PointCloudRefreshAsync : PointCloudJob {
    struct Target {
      std::shared_ptr<const CadPointCloud> was;
      std::shared_ptr<const CadPointCloud> now;  ///< null when the scan could not be read
      std::string note;                          ///< for the log
    };
    std::vector<Target> targets;

    ~PointCloudRefreshAsync() { finishWorker(); }
  };
  std::unique_ptr<PointCloudRefreshAsync> pointCloudRefreshAsync;
