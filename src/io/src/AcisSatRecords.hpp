#include <string>
#include <vector>

namespace acissat {

struct SatRecord {
  std::string type;
  std::vector<std::string> fields;
};

constexpr double kTol = 1e-6;
constexpr double kPi = 3.14159265358979323846;

std::vector<SatRecord> Tokenize(const std::string& sat);
bool DetectPlantAsmSatStream(const std::vector<SatRecord>& recs);
double HeaderMmPerUnit(const std::string& sat);
void AdaptPlantAsmBodyRecord(std::vector<SatRecord>& recs);
void AdaptPlantAsmLumpShellRecords(std::vector<SatRecord>& recs);
void AdaptPlantAsmEdgeRecords(std::vector<SatRecord>& recs);
void AdaptPlantAsmVertexPointAndGeometryRecords(std::vector<SatRecord>& recs);
void AdaptPlantAsmCoedgeRecords(std::vector<SatRecord>& recs);
void AdaptPlantAsmLoopRecords(std::vector<SatRecord>& recs);
void SynthesizeBodyLumpIfMissing(std::vector<SatRecord>& recs);
bool NormalizeRealAcisSchema(std::vector<SatRecord>& recs);

}  // namespace acissat
