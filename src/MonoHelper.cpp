#include "MonoHelper.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>

namespace offsets {
    // mono-2.0-bdwgc.dll verified RVAs (Unity 6000.6.11f1 MonoBleedingEdge)
    constexpr uintptr_t kMonoRootDomainRva = 0x740FA0;
    constexpr uintptr_t kMonoAssembliesRva = 0x740FB0;

    // Mono internal structs
    constexpr uintptr_t kDomainId            = 0x94;
    constexpr uintptr_t kAssemblyImage       = 0x60;
    constexpr uintptr_t kImageName           = 0x30;
    constexpr uintptr_t kImageClassBuckets   = 0x4E8;
    constexpr uintptr_t kImageClassTable     = 0x4F0;
    constexpr uintptr_t kClassName           = 0x48;
    constexpr uintptr_t kClassVtableSize     = 0x5C;
    constexpr uintptr_t kClassRuntimeInfo    = 0xD0;
    constexpr uintptr_t kClassNextCache      = 0x108;
    constexpr uintptr_t kVtableStaticPtrOff  = 0x48;

    // Managed List<T> and System.Array
    constexpr uintptr_t kListItems           = 0x10;
    constexpr uintptr_t kListSize            = 0x18;
    constexpr uintptr_t kArrayFirstElem      = 0x20;

    // ModArena.Core.HealthComponent
    constexpr uintptr_t kHcCachedPtr         = 0x10;
    constexpr uintptr_t kHcEntityName        = 0x20;
    constexpr uintptr_t kHcHeadTransform     = 0x28;
    constexpr uintptr_t kHcDynamicBlockStart = 0x58;

    // ModArena.Player.ThirdPersonMotor
    constexpr uintptr_t kMotorCameraRig      = 0x28;

    // ModArena.Player.ThirdPersonCamera
    constexpr uintptr_t kTpCamUnityCam       = 0x28;
    constexpr uintptr_t kTpCamDefaultFov     = 0x48;
    constexpr uintptr_t kTpCamYaw            = 0x70;
    constexpr uintptr_t kTpCamPitch          = 0x74;

    // Native Unity 6 structs (UnityPlayer.dll)
    constexpr uintptr_t kCompGcHandle        = 0x20;
    constexpr uintptr_t kCompGameObject      = 0x28;
    constexpr uintptr_t kGoComponentsArr     = 0x28;
    constexpr uintptr_t kGoComponentsCount   = 0x38;
    constexpr uintptr_t kTrHierarchy         = 0x30;
    constexpr uintptr_t kTrIndex             = 0x38;
    constexpr uintptr_t kHierarchyTrsArr     = 0x18;
    constexpr uintptr_t kHierarchyParentArr  = 0x20;

    // Native Unity::Camera
    constexpr uintptr_t kNativeCamProjM11    = 0x0CC;
    constexpr uintptr_t kNativeCamViewProj   = 0x0F8;
    constexpr uintptr_t kNativeCamWorldPos   = 0x454;
    constexpr uintptr_t kNativeCamAspect     = 0x4F0;
} // namespace offsets

namespace {
#pragma pack(push, 1)
struct HcDynamicBlock {
    uint8_t isPlayer;        // +0x00 (0x58)
    uint8_t isTrainingDummy; // +0x01 (0x59)
    uint8_t pad0[2];         // +0x02
    float maxHealth;         // +0x04 (0x5C)
    float currentHealth;     // +0x08 (0x60)
    float maxShield;         // +0x0C (0x64)
    float currentShield;     // +0x10 (0x68)
    float regenDelay;        // +0x14 (0x6C)
    float regenRate;         // +0x18 (0x70)
    uint8_t autoRevive;      // +0x1C (0x74)
    uint8_t pad1[3];         // +0x1D
    float reviveDelay;       // +0x20 (0x78)
    uint8_t isDead;          // +0x24 (0x7C)
};
#pragma pack(pop)
static_assert(sizeof(HcDynamicBlock) == 37, "HcDynamicBlock size mismatch");
static_assert(offsetof(HcDynamicBlock, maxHealth) == 0x04, "MaxHealth offset mismatch");
static_assert(offsetof(HcDynamicBlock, currentHealth) == 0x08, "CurrentHealth offset mismatch");
static_assert(offsetof(HcDynamicBlock, currentShield) == 0x10, "CurrentShield offset mismatch");
static_assert(offsetof(HcDynamicBlock, isDead) == 0x24, "IsDead offset mismatch");
} // namespace

MonoHelper::MonoHelper(ProcessReader& reader) : proc_(reader) {}

void MonoHelper::reset() {
    initialized_ = false;
    monoBase_ = 0;
    rootDomain_ = 0;
    domainId_ = 0;
    csharpImage_ = 0;
    hcClass_ = 0;
    hcStaticData_ = 0;
    tpMotorClass_ = 0;
    cachedNativeCam_ = 0;
    cachedTpCamManaged_ = 0;
    entityCache_.clear();
}

bool MonoHelper::initialize() {
    reset();
    if (!proc_.isOpen()) return false;

    monoBase_ = proc_.getModuleBase(L"mono-2.0-bdwgc.dll");
    if (!monoBase_) {
        ProcessReader::log("mono-2.0-bdwgc.dll not found in target process");
        return false;
    }

    if (!proc_.read<uintptr_t>(monoBase_ + offsets::kMonoRootDomainRva, rootDomain_) || !rootDomain_) {
        ProcessReader::log("Failed to read Mono root domain");
        return false;
    }
    proc_.read<int32_t>(rootDomain_ + offsets::kDomainId, domainId_);

    uintptr_t node = 0;
    if (!proc_.read<uintptr_t>(monoBase_ + offsets::kMonoAssembliesRva, node)) {
        ProcessReader::log("Failed to read Mono assemblies list");
        return false;
    }

    for (int guard = 0; node != 0 && guard < 512; ++guard) {
        uintptr_t assembly = proc_.readVal<uintptr_t>(node);
        uintptr_t image = assembly ? proc_.readVal<uintptr_t>(assembly + offsets::kAssemblyImage) : 0;
        if (image) {
            std::string name = proc_.readCStr(proc_.readVal<uintptr_t>(image + offsets::kImageName), 64);
            if (name == "Assembly-CSharp") {
                csharpImage_ = image;
                break;
            }
        }
        node = proc_.readVal<uintptr_t>(node + 8);
    }

    if (!csharpImage_) {
        ProcessReader::log("Assembly-CSharp image not loaded yet");
        return false;
    }

    hcClass_ = findClassInImage(csharpImage_, "HealthComponent");
    tpMotorClass_ = findClassInImage(csharpImage_, "ThirdPersonMotor");
    if (!hcClass_) {
        ProcessReader::log("HealthComponent MonoClass not found");
        return false;
    }

    hcStaticData_ = getStaticFieldData(hcClass_);
    if (!hcStaticData_) {
        ProcessReader::log("HealthComponent static field data not initialized yet");
        return false;
    }

    initialized_ = true;
    return true;
}

uintptr_t MonoHelper::findClassInImage(uintptr_t image, const char* targetName) const {
    if (!image || !targetName) return 0;

    int32_t numBuckets = 0;
    uintptr_t tablePtr = 0;
    if (!proc_.read<int32_t>(image + offsets::kImageClassBuckets, numBuckets) || numBuckets <= 0 || numBuckets > 4096) {
        return 0;
    }
    if (!proc_.read<uintptr_t>(image + offsets::kImageClassTable, tablePtr) || !tablePtr) {
        return 0;
    }

    std::vector<uintptr_t> buckets(static_cast<size_t>(numBuckets));
    if (!proc_.readBuffer(tablePtr, buckets.data(), static_cast<SIZE_T>(numBuckets) * sizeof(uintptr_t))) {
        return 0;
    }

    for (int32_t i = 0; i < numBuckets; ++i) {
        uintptr_t klass = buckets[static_cast<size_t>(i)];
        for (int chainGuard = 0; klass != 0 && chainGuard < 128; ++chainGuard) {
            std::string cn = proc_.readCStr(proc_.readVal<uintptr_t>(klass + offsets::kClassName), 96);
            if (cn == targetName) {
                return klass;
            }
            klass = proc_.readVal<uintptr_t>(klass + offsets::kClassNextCache);
        }
    }
    return 0;
}

uintptr_t MonoHelper::getStaticFieldData(uintptr_t klass) const {
    if (!klass) return 0;
    int32_t vtableSize = 0;
    uintptr_t runtimeInfo = 0;
    if (!proc_.read<int32_t>(klass + offsets::kClassVtableSize, vtableSize) || vtableSize < 0 || vtableSize > 4096) {
        return 0;
    }
    if (!proc_.read<uintptr_t>(klass + offsets::kClassRuntimeInfo, runtimeInfo) || !runtimeInfo) {
        return 0;
    }
    uintptr_t vtable = proc_.readVal<uintptr_t>(runtimeInfo + 8 + static_cast<uintptr_t>(domainId_) * 8);
    if (!vtable) return 0;
    return proc_.readVal<uintptr_t>(vtable + offsets::kVtableStaticPtrOff + static_cast<uintptr_t>(vtableSize) * 8);
}

bool MonoHelper::readTransformPos(uintptr_t nativeTr, math::Vec3& outPos) const {
    if (!nativeTr) return false;

    uintptr_t hierarchy = 0;
    int32_t index = -1;
    if (!proc_.read<uintptr_t>(nativeTr + offsets::kTrHierarchy, hierarchy) || !hierarchy) return false;
    if (!proc_.read<int32_t>(nativeTr + offsets::kTrIndex, index) || index < 0 || index > 65535) return false;

    uintptr_t trsArr = proc_.readVal<uintptr_t>(hierarchy + offsets::kHierarchyTrsArr);
    uintptr_t parentArr = proc_.readVal<uintptr_t>(hierarchy + offsets::kHierarchyParentArr);
    if (!trsArr || !parentArr) return false;

    math::TRS selfTrs{};
    if (!proc_.read<math::TRS>(trsArr + static_cast<uintptr_t>(index) * sizeof(math::TRS), selfTrs)) {
        return false;
    }

    math::Vec3 worldPos = selfTrs.pos;
    int32_t parent = -1;
    if (!proc_.read<int32_t>(parentArr + static_cast<uintptr_t>(index) * sizeof(int32_t), parent)) {
        return false;
    }

    for (int step = 0; parent >= 0 && step < 32; ++step) {
        if (parent > 65535) return false;
        math::TRS pTrs{};
        if (!proc_.read<math::TRS>(trsArr + static_cast<uintptr_t>(parent) * sizeof(math::TRS), pTrs)) {
            return false;
        }
        worldPos.x *= pTrs.scale.x;
        worldPos.y *= pTrs.scale.y;
        worldPos.z *= pTrs.scale.z;
        worldPos = math::QuatRotate(pTrs.rot, worldPos) + pTrs.pos;

        int32_t nextParent = -1;
        if (!proc_.read<int32_t>(parentArr + static_cast<uintptr_t>(parent) * sizeof(int32_t), nextParent)) {
            return false;
        }
        parent = nextParent;
    }

    if (!math::IsFinite(worldPos)) return false;
    outPos = worldPos;
    return true;
}

bool MonoHelper::readBodyParts(uintptr_t nativeHeadTr, BodySkeleton& outSkel, math::Vec3& outFootPos, math::Vec3& outHeadPos) const {
    if (!nativeHeadTr) return false;

    uintptr_t hierarchy = 0;
    int32_t headIdx = -1;
    if (!proc_.read<uintptr_t>(nativeHeadTr + offsets::kTrHierarchy, hierarchy) || !hierarchy) return false;
    if (!proc_.read<int32_t>(nativeHeadTr + offsets::kTrIndex, headIdx) || headIdx < 8 || headIdx > 65500) return false;

    uintptr_t trsArr = proc_.readVal<uintptr_t>(hierarchy + offsets::kHierarchyTrsArr);
    uintptr_t parentArr = proc_.readVal<uintptr_t>(hierarchy + offsets::kHierarchyParentArr);
    if (!trsArr || !parentArr) return false;

    const int32_t visIdx = headIdx - 8;

    int32_t nodeParents[11]{};
    if (!proc_.readBuffer(parentArr + static_cast<uintptr_t>(visIdx) * sizeof(int32_t), nodeParents, sizeof(nodeParents))) {
        return false;
    }
    // Verify BuildHumanoidTargetMesh layout: Torso(2)..Head(8) parented to visIdx, EyeVisor(9) parented to headIdx.
    if (nodeParents[2] != visIdx || nodeParents[8] != visIdx || nodeParents[9] != headIdx) {
        return false;
    }

    math::TRS localNodes[11]{};
    if (!proc_.readBuffer(trsArr + static_cast<uintptr_t>(visIdx) * sizeof(math::TRS), localNodes, sizeof(localNodes))) {
        return false;
    }

    math::Vec3 visWorldPos = localNodes[0].pos;
    math::Quat visWorldRot = localNodes[0].rot;
    math::Vec3 visWorldScale = localNodes[0].scale;

    int32_t parent = nodeParents[0];
    for (int step = 0; parent >= 0 && step < 32; ++step) {
        if (parent > 65535) return false;
        math::TRS pTrs{};
        if (!proc_.read<math::TRS>(trsArr + static_cast<uintptr_t>(parent) * sizeof(math::TRS), pTrs)) {
            return false;
        }
        visWorldPos.x *= pTrs.scale.x;
        visWorldPos.y *= pTrs.scale.y;
        visWorldPos.z *= pTrs.scale.z;
        visWorldPos = math::QuatRotate(pTrs.rot, visWorldPos) + pTrs.pos;
        visWorldRot = math::QuatMul(pTrs.rot, visWorldRot);
        visWorldScale.x *= pTrs.scale.x;
        visWorldScale.y *= pTrs.scale.y;
        visWorldScale.z *= pTrs.scale.z;

        int32_t nextParent = -1;
        if (!proc_.read<int32_t>(parentArr + static_cast<uintptr_t>(parent) * sizeof(int32_t), nextParent)) {
            return false;
        }
        parent = nextParent;
    }

    if (!math::IsFinite(visWorldPos)) return false;

    auto toWorld = [&](const math::Vec3& localPos) -> math::Vec3 {
        const math::Vec3 scaled{
            localPos.x * visWorldScale.x,
            localPos.y * visWorldScale.y,
            localPos.z * visWorldScale.z
        };
        return visWorldPos + math::QuatRotate(visWorldRot, scaled);
    };

    auto makePart = [&](const math::TRS& nodeTrs) -> BodyPartBox {
        BodyPartBox part{};
        part.center = toWorld(nodeTrs.pos);
        part.halfExtents = {
            std::fabs(nodeTrs.scale.x * visWorldScale.x) * 0.5f,
            std::fabs(nodeTrs.scale.y * visWorldScale.y) * 0.5f,
            std::fabs(nodeTrs.scale.z * visWorldScale.z) * 0.5f
        };
        part.rotation = math::QuatMul(visWorldRot, nodeTrs.rot);
        const math::Vec3 upHalf = math::QuatRotate(part.rotation, {0.0f, part.halfExtents.y, 0.0f});
        part.topJoint = part.center + upHalf;
        part.bottomJoint = part.center - upHalf;
        return part;
    };

    outSkel.parts[PART_TORSO]     = makePart(localNodes[2]); // node[headIdx - 6]
    outSkel.parts[PART_LEFT_LEG]  = makePart(localNodes[4]); // node[headIdx - 4]
    outSkel.parts[PART_RIGHT_LEG] = makePart(localNodes[5]); // node[headIdx - 3]
    outSkel.parts[PART_LEFT_ARM]  = makePart(localNodes[6]); // node[headIdx - 2]
    outSkel.parts[PART_RIGHT_ARM] = makePart(localNodes[7]); // node[headIdx - 1]
    outSkel.parts[PART_HEAD]      = makePart(localNodes[8]); // node[headIdx]

    const BodyPartBox& headBox = outSkel.parts[PART_HEAD];
    const BodyPartBox& torsoBox = outSkel.parts[PART_TORSO];
    const BodyPartBox& lArmBox = outSkel.parts[PART_LEFT_ARM];
    const BodyPartBox& rArmBox = outSkel.parts[PART_RIGHT_ARM];
    const BodyPartBox& lLegBox = outSkel.parts[PART_LEFT_LEG];
    const BodyPartBox& rLegBox = outSkel.parts[PART_RIGHT_LEG];

    outSkel.headCenter = headBox.center;
    outSkel.eyeVisorPos = headBox.center + math::QuatRotate(headBox.rotation, {
        localNodes[9].pos.x * headBox.halfExtents.x * 2.0f,
        localNodes[9].pos.y * headBox.halfExtents.y * 2.0f,
        localNodes[9].pos.z * headBox.halfExtents.z * 2.0f
    });
    outSkel.neckPos       = torsoBox.topJoint;
    outSkel.chestCorePos  = toWorld(localNodes[3].pos);
    outSkel.pelvisPos     = torsoBox.bottomJoint;
    outSkel.leftShoulder  = lArmBox.topJoint;
    outSkel.leftElbow     = lArmBox.center;
    outSkel.leftHand      = lArmBox.bottomJoint;
    outSkel.rightShoulder = rArmBox.topJoint;
    outSkel.rightElbow    = rArmBox.center;
    outSkel.rightHand     = rArmBox.bottomJoint;
    outSkel.muzzlePos     = toWorld(localNodes[10].pos);
    outSkel.leftHip       = lLegBox.topJoint;
    outSkel.leftKnee      = lLegBox.center;
    outSkel.leftFoot      = lLegBox.bottomJoint;
    outSkel.rightHip      = rLegBox.topJoint;
    outSkel.rightKnee     = rLegBox.center;
    outSkel.rightFoot     = rLegBox.bottomJoint;
    outSkel.hasBodyParts  = true;

    outFootPos = visWorldPos;
    outHeadPos = outSkel.headCenter;
    return true;
}

uintptr_t MonoHelper::getGameObjectRootTransform(uintptr_t nativeComp) const {
    if (!nativeComp) return 0;
    uintptr_t go = proc_.readVal<uintptr_t>(nativeComp + offsets::kCompGameObject);
    if (!go) return 0;
    uintptr_t compArr = proc_.readVal<uintptr_t>(go + offsets::kGoComponentsArr);
    int32_t compCount = proc_.readVal<int32_t>(go + offsets::kGoComponentsCount, 0);
    if (!compArr || compCount <= 0 || compCount > 128) return 0;
    return proc_.readVal<uintptr_t>(compArr + 8);
}

uintptr_t MonoHelper::findThirdPersonMotorOnPlayer(uintptr_t nativePlayerHc) const {
    if (!nativePlayerHc) return 0;
    uintptr_t go = proc_.readVal<uintptr_t>(nativePlayerHc + offsets::kCompGameObject);
    if (!go) return 0;
    uintptr_t compArr = proc_.readVal<uintptr_t>(go + offsets::kGoComponentsArr);
    int32_t compCount = proc_.readVal<int32_t>(go + offsets::kGoComponentsCount, 0);
    if (!compArr || compCount <= 0 || compCount > 64) return 0;

    for (int32_t c = 0; c < compCount; ++c) {
        uintptr_t entryAddr = compArr + static_cast<uintptr_t>(c) * 16;
        int32_t classId = proc_.readVal<int32_t>(entryAddr);
        uintptr_t nativeComp = proc_.readVal<uintptr_t>(entryAddr + 8);
        if (classId != 66 || !nativeComp) continue;

        uintptr_t gcHandle = proc_.readVal<uintptr_t>(nativeComp + offsets::kCompGcHandle);
        uintptr_t managedObj = gcHandle ? proc_.readVal<uintptr_t>(gcHandle) : 0;
        uintptr_t vtable = managedObj ? proc_.readVal<uintptr_t>(managedObj) : 0;
        uintptr_t klass = vtable ? proc_.readVal<uintptr_t>(vtable) : 0;
        if (!klass) continue;

        if (tpMotorClass_ && klass == tpMotorClass_) {
            return managedObj;
        }
        if (proc_.readCStr(proc_.readVal<uintptr_t>(klass + offsets::kClassName), 64) == "ThirdPersonMotor") {
            return managedObj;
        }
    }
    return 0;
}

bool MonoHelper::readCameraFromMotor(uintptr_t tpMotorManaged, CameraData& outCamera) const {
    uintptr_t tpCam = cachedTpCamManaged_;
    if (tpMotorManaged) {
        uintptr_t rig = proc_.readVal<uintptr_t>(tpMotorManaged + offsets::kMotorCameraRig);
        if (rig) tpCam = rig;
    }
    if (!tpCam) return false;

    uintptr_t nativeCam = cachedNativeCam_;
    if (!nativeCam) {
        uintptr_t camManaged = proc_.readVal<uintptr_t>(tpCam + offsets::kTpCamUnityCam);
        nativeCam = camManaged ? proc_.readVal<uintptr_t>(camManaged + offsets::kHcCachedPtr) : 0;
    }
    if (!nativeCam) return false;

    math::Vec3 pos{};
    if (!proc_.read<math::Vec3>(nativeCam + offsets::kNativeCamWorldPos, pos) || !math::IsFinite(pos)) {
        cachedNativeCam_ = 0;
        cachedTpCamManaged_ = 0;
        return false;
    }

    float vp[16]{};
    if (!proc_.readBuffer(nativeCam + offsets::kNativeCamViewProj, vp, sizeof(vp))) {
        cachedNativeCam_ = 0;
        cachedTpCamManaged_ = 0;
        return false;
    }

    cachedTpCamManaged_ = tpCam;
    cachedNativeCam_ = nativeCam;

    outCamera.position = pos;
    std::memcpy(outCamera.viewProj, vp, sizeof(vp));
    proc_.read<float>(tpCam + offsets::kTpCamYaw, outCamera.yaw);
    proc_.read<float>(tpCam + offsets::kTpCamPitch, outCamera.pitch);

    float aspect = 16.0f / 9.0f;
    if (proc_.read<float>(nativeCam + offsets::kNativeCamAspect, aspect) && std::isfinite(aspect) && aspect > 0.2f && aspect < 10.0f) {
        outCamera.aspect = aspect;
    }

    float projM11 = 0.0f;
    float defaultFov = 68.0f;
    proc_.read<float>(tpCam + offsets::kTpCamDefaultFov, defaultFov);
    if (proc_.read<float>(nativeCam + offsets::kNativeCamProjM11, projM11) && std::isfinite(projM11) && projM11 > 0.05f) {
        outCamera.fov = 2.0f * std::atan(1.0f / projM11) * (180.0f / 3.14159265f);
    } else if (std::isfinite(defaultFov) && defaultFov > 10.0f && defaultFov < 170.0f) {
        outCamera.fov = defaultFov;
    }

    outCamera.valid = true;
    return true;
}

bool MonoHelper::updateSnapshot(std::vector<EntityData>& outEntities, CameraData& outCamera, math::Vec3& outPlayerPos) {
    outEntities.clear();
    outCamera = CameraData{};
    if (!initialized_) return false;

    uintptr_t listObj = 0;
    if (!hcStaticData_ || !proc_.read<uintptr_t>(hcStaticData_, listObj) || !listObj) {
        hcStaticData_ = getStaticFieldData(hcClass_);
        if (!hcStaticData_ || !proc_.read<uintptr_t>(hcStaticData_, listObj) || !listObj) {
            return false;
        }
    }

    uintptr_t itemsArr = 0;
    int32_t count = 0;
    if (!proc_.read<uintptr_t>(listObj + offsets::kListItems, itemsArr) || !itemsArr) return false;
    if (!proc_.read<int32_t>(listObj + offsets::kListSize, count)) return false;

    if (entityCache_.size() > 512) {
        entityCache_.clear();
    }

    if (count <= 0) {
        readCameraFromMotor(0, outCamera);
        return true;
    }
    count = (std::min)(count, 256);

    std::vector<uintptr_t> ptrs(static_cast<size_t>(count));
    if (!proc_.readBuffer(itemsArr + offsets::kArrayFirstElem, ptrs.data(), static_cast<SIZE_T>(count) * sizeof(uintptr_t))) {
        return false;
    }

    bool hasPlayerPos = false;
    uintptr_t playerNativeHc = 0;

    outEntities.reserve(static_cast<size_t>(count));

    for (uintptr_t hcPtr : ptrs) {
        if (!hcPtr) continue;

        HcDynamicBlock dyn{};
        if (!proc_.readBuffer(hcPtr + offsets::kHcDynamicBlockStart, &dyn, sizeof(dyn))) {
            continue;
        }
        if (dyn.isDead != 0) continue;

        auto cacheIt = entityCache_.find(hcPtr);
        if (cacheIt == entityCache_.end()) {
            CachedEntityMeta meta{};
            meta.nativeHc = proc_.readVal<uintptr_t>(hcPtr + offsets::kHcCachedPtr);
            if (!meta.nativeHc) continue;
            meta.name = proc_.readMonoString(proc_.readVal<uintptr_t>(hcPtr + offsets::kHcEntityName));
            if (meta.name.empty()) meta.name = "Entity";
            meta.rootTr = getGameObjectRootTransform(meta.nativeHc);
            uintptr_t headManaged = proc_.readVal<uintptr_t>(hcPtr + offsets::kHcHeadTransform);
            meta.nativeHeadTr = headManaged ? proc_.readVal<uintptr_t>(headManaged + offsets::kHcCachedPtr) : 0;
            meta.isPlayer = dyn.isPlayer;
            meta.isTrainingDummy = dyn.isTrainingDummy;
            meta.refreshTicks = 0;
            cacheIt = entityCache_.emplace(hcPtr, std::move(meta)).first;
        } else {
            CachedEntityMeta& meta = cacheIt->second;
            if (meta.nativeHeadTr == 0 && meta.refreshTicks < 8 && dyn.isPlayer == 0) {
                ++meta.refreshTicks;
                std::string updatedName = proc_.readMonoString(proc_.readVal<uintptr_t>(hcPtr + offsets::kHcEntityName));
                if (!updatedName.empty()) meta.name = std::move(updatedName);
                uintptr_t headManaged = proc_.readVal<uintptr_t>(hcPtr + offsets::kHcHeadTransform);
                if (headManaged) {
                    meta.nativeHeadTr = proc_.readVal<uintptr_t>(headManaged + offsets::kHcCachedPtr);
                }
            }
        }

        const CachedEntityMeta& meta = cacheIt->second;
        if (!meta.rootTr) continue;

        EntityData ent{};
        ent.address = hcPtr;
        ent.name = meta.name;
        ent.isPlayer = (dyn.isPlayer != 0);
        ent.isTrainingDummy = (dyn.isTrainingDummy != 0);
        ent.maxHealth = dyn.maxHealth;
        ent.health = dyn.currentHealth;
        ent.maxShield = dyn.maxShield;
        ent.shield = dyn.currentShield;
        ent.isDead = false;

        if (!ent.isPlayer && meta.nativeHeadTr && readBodyParts(meta.nativeHeadTr, ent.skeleton, ent.footPos, ent.headPos)) {
            // All 6 body-part hitboxes and articulated joints extracted directly from TransformHierarchy.
        } else {
            if (!readTransformPos(meta.rootTr, ent.footPos)) {
                entityCache_.erase(cacheIt);
                continue;
            }
            if (meta.nativeHeadTr && readTransformPos(meta.nativeHeadTr, ent.headPos)) {
                // Player or non-standard rig head position read succeeded.
            } else {
                ent.headPos = ent.footPos + math::Vec3{0.0f, 1.45f, 0.0f};
                if (!ent.isPlayer && !ent.isTrainingDummy) {
                    ent.isHazardProp = true;
                }
            }
        }

        if (ent.isPlayer) {
            outPlayerPos = ent.footPos;
            hasPlayerPos = true;
            playerNativeHc = meta.nativeHc;
        }

        outEntities.push_back(std::move(ent));
    }

    if (cachedNativeCam_ && readCameraFromMotor(0, outCamera)) {
        // Fast cached camera read succeeded.
    } else if (playerNativeHc) {
        uintptr_t tpMotorManaged = findThirdPersonMotorOnPlayer(playerNativeHc);
        readCameraFromMotor(tpMotorManaged, outCamera);
    }

    const math::Vec3 origin = outCamera.valid ? outCamera.position : (hasPlayerPos ? outPlayerPos : math::Vec3{});
    if (outCamera.valid || hasPlayerPos) {
        for (auto& ent : outEntities) {
            ent.distance = math::Distance(origin, ent.footPos);
        }
    }

    return true;
}
