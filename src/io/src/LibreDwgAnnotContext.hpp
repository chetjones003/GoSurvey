#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

struct AppCommandState;
struct CadAnnotation;
struct CadBlockRef;
struct CadFilledRegion;
struct CadMultileader;
struct _dwg_DIMENSION_common;
struct _dwg_entity_HATCH;
struct _dwg_entity_INSERT;
struct _dwg_entity_MTEXT;
struct _dwg_entity_MULTILEADER;
struct _dwg_entity_TEXT;
struct _dwg_object_entity;
struct _dwg_object_MTEXTOBJECTCONTEXTDATA;
struct _dwg_object;
struct _dwg_struct;

enum class DwgExportDimContextKind { Aligned, Linear, Angular };

/// Caches SCALE handles and counts during R2010+ DWG export (REQ-384 inc 2+).
struct DwgExportAnnotContext {
  bool enabled = false;
  _dwg_struct* dwg = nullptr;
  std::unordered_map<std::string, std::uint64_t> scaleNameToHandle;
  int mtextContextObjectsWritten = 0;
  int textContextObjectsWritten = 0;
  int blkrefContextObjectsWritten = 0;
  int dimContextObjectsWritten = 0;
  int mleaderContextObjectsWritten = 0;
  int hatchContextObjectsWritten = 0;
};

void DwgExportAnnotContextInit(DwgExportAnnotContext* ctx, _dwg_struct* dwg, bool r2010OrNewer);

void DwgExportAnnotContextRegisterScale(DwgExportAnnotContext* ctx, std::string_view scaleName,
                                        std::uint64_t absoluteRef);

/// \p writtenUnitsPerPlottedInch is the annotation scale \p mtext was written at (issue #1685): each scale's
/// context gets the frame sized for that scale. 0 copies the entity's frame into every context.
bool DwgExportAttachMtextAnnotationContext(DwgExportAnnotContext* ctx, _dwg_object_entity* ent,
                                           const _dwg_entity_MTEXT* mtext, const CadAnnotation& an,
                                           const AppCommandState& st, double writtenUnitsPerPlottedInch = 0.0);

bool DwgExportAttachTextAnnotationContext(DwgExportAnnotContext* ctx, _dwg_object_entity* ent,
                                          const _dwg_entity_TEXT* text, const CadAnnotation& an,
                                          const AppCommandState& st);

bool DwgExportAttachBlkrefAnnotationContext(DwgExportAnnotContext* ctx, _dwg_object_entity* ent,
                                            const _dwg_entity_INSERT* insert, const CadBlockRef& ref,
                                            const AppCommandState& st);

bool DwgExportAttachDimensionAnnotationContext(DwgExportAnnotContext* ctx, _dwg_object_entity* ent,
                                               const _dwg_DIMENSION_common* common,
                                               DwgExportDimContextKind kind, const CadAnnotation& an,
                                               const AppCommandState& st);

bool DwgExportAttachMleaderAnnotationContext(DwgExportAnnotContext* ctx, _dwg_object_entity* ent,
                                             const _dwg_entity_MULTILEADER* mleader,
                                             const CadMultileader& ml, const AppCommandState& st);

bool DwgExportAttachHatchAnnotationContext(DwgExportAnnotContext* ctx, _dwg_object_entity* ent,
                                           const _dwg_entity_HATCH* hatch, const CadFilledRegion& fr,
                                           const AppCommandState& st);

void DwgExportAnnotContextAppendLog(const DwgExportAnnotContext& ctx, std::vector<std::string>& log);

void DwgAnnotContextImportBegin();
void DwgAnnotContextImportScan(const _dwg_struct* dwg);
void DwgAnnotContextImportAppendLog(std::vector<std::string>& log);
int DwgAnnotContextCountObjects(const _dwg_struct* dwg);
/// Default-scale context object for an entity extension dictionary, if any (REQ-384 inc 4).
const _dwg_object* DwgImportResolveDefaultContextObject(const _dwg_struct* dwg,
                                                        const _dwg_object_entity* ent);
void DwgImportAnnotativeScaleNames(const _dwg_struct* dwg, const _dwg_object_entity* ent,
                                   std::vector<std::string>* names);
/// Issue #1685: an annotative TEXT/MTEXT stores its height and frame at the scale of its default context.
/// Model units per paper unit of that scale, or 0 when the entity has no default context naming a scale.
double DwgImportDefaultContextUnitsPerPlottedInch(const _dwg_struct* dwg, const _dwg_object_entity* ent);
/// The entity's MTEXT context for the SCALE object \p scaleHandle, or null.
const _dwg_object_MTEXTOBJECTCONTEXTDATA* DwgImportMtextContextForScale(const _dwg_struct* dwg,
                                                                      const _dwg_object_entity* ent,
                                                                      std::uint64_t scaleHandle);
int DwgImportDefaultContextMergeCount();
void DwgImportNoteDefaultContextMerged();

struct DwgAnnotContextExportLossCounts {
  size_t annotativeWithoutContext = 0;
  size_t hatchSimplifiedContext = 0;
};

DwgAnnotContextExportLossCounts DwgExportAnnotContextLossCounts(const AppCommandState& st);

bool DwgTestAddBareMtextContextObject(_dwg_struct* dwg);
