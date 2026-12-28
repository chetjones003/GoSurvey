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
  bool pointCloudPipeSquare = false;       ///< pipes from a scan are squared up instead of drawn as scanned
  double pointCloudPipeTolerance = 3.0;    ///< degrees off that squaring up still puts right
  bool pointCloudPipeFlanges = true;       ///< pipes from a scan get the flanges found on them
  bool pointCloudFlangeNozzle = false;     ///< POINTCLOUDFLANGE makes nozzles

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

  /// A pipe being followed through the scan for POINTCLOUDPIPE or POINTCLOUDFLANGE, reaped by \ref TickPointCloudPipe.
  struct PointCloudPipeAsync : PointCloudJob {
    std::vector<std::shared_ptr<const CadPointCloud>> clouds;
    ray3d::Vec3 at;  ///< the scan point clicked, drawing coordinates
    pipetrace::Settings settings;
    // Results.
    pipetrace::Trace trace;
    std::string error;

    ~PointCloudPipeAsync() { finishWorker(); }
  };
  std::unique_ptr<PointCloudPipeAsync> pointCloudPipeAsync;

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
