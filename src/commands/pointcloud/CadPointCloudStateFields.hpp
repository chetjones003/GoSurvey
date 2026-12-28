  // Members of AppCommandState (issue #1953). Included inside the struct, like the other *StateFields.hpp files.

  // Point Cloud tab settings, for the session.
  bool pointCloudClipKeepInside = true;  ///< a new clip keeps what is inside it, not outside
  int pointCloudPaintClass = 2;          ///< class POINTCLOUDCLASS gives (2: ground)
  double pointCloudStrayDistance = 0.0;  ///< drawing units; 0: worked out from the scan's density
  int pointCloudStrayNeighbours = 10;    ///< a point with fewer others near it is stray
  double pointCloudThinSpacing = 0.1;    ///< drawing units, last used by POINTCLOUDTHIN

  /// One POINTCLOUDSTRAY run: a one-shot worker, as \ref PointCloudImportAsync is. The worker touches only this struct;
  /// \ref TickPointCloudStray reaps it.
  struct PointCloudStrayAsync {
    struct Target {
      std::uint64_t entityId = 0;
      std::shared_ptr<const CadPointCloud> cloud;  ///< as it was when the run started
      // Results.
      std::string layer;  ///< the class file written
      std::vector<std::uint8_t> previewClasses, hiddenPreviewClasses;
      std::int64_t strayCount = 0;
      double distance = 0.0;  ///< used, drawing units
      std::string error;      ///< empty when it worked
    };
    std::vector<Target> targets;
    double distance = 0.0;
    int neighbours = 0;
    std::atomic<std::int64_t> pointsRead{0};
    std::int64_t pointsToRead = 0;
    std::atomic<bool> cancelRequested{false};
    std::atomic<bool> done{false};
    std::thread thread;

    ~PointCloudStrayAsync() {
      cancelRequested.store(true, std::memory_order_release);
      if (thread.joinable()) thread.join();
    }
  };
  std::unique_ptr<PointCloudStrayAsync> pointCloudStrayAsync;
