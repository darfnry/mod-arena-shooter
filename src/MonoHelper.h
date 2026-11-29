#pragma once

#include "MathUtils.h"
#include "ProcessReader.h"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

enum BodyPartId : int {
    PART_HEAD = 0,
    PART_TORSO = 1,
    PART_LEFT_ARM = 2,
    PART_RIGHT_ARM = 3,
    PART_LEFT_LEG = 4,
    PART_RIGHT_LEG = 5,
    PART_COUNT = 6
};

struct BodyPartBox {
    math::Vec3 center{};
    math::Vec3 halfExtents{};
    math::Quat rotation{};
    math::Vec3 topJoint{};
    math::Vec3 bottomJoint{};
};

struct BodySkeleton {
    bool hasBodyParts = false;
    BodyPartBox parts[PART_COUNT]{};
    math::Vec3 headCenter{};
    math::Vec3 eyeVisorPos{};
    math::Vec3 neckPos{};
    math::Vec3 chestCorePos{};
    math::Vec3 pelvisPos{};
    math::Vec3 leftShoulder{};
    math::Vec3 leftElbow{};
    math::Vec3 leftHand{};
    math::Vec3 rightShoulder{};
    math::Vec3 rightElbow{};
    math::Vec3 rightHand{};
    math::Vec3 muzzlePos{};
    math::Vec3 leftHip{};
    math::Vec3 leftKnee{};
    math::Vec3 leftFoot{};
    math::Vec3 rightHip{};
    math::Vec3 rightKnee{};
    math::Vec3 rightFoot{};
};

struct EntityData {
    uintptr_t address = 0;
    std::string name;
    bool isPlayer = false;
    bool isTrainingDummy = false;
    bool isHazardProp = false;
    bool isDead = false;
    float health = 0.0f;
    float maxHealth = 0.0f;
    float shield = 0.0f;
    float maxShield = 0.0f;
    math::Vec3 footPos{};
    math::Vec3 headPos{};
    BodySkeleton skeleton{};
    float distance = 0.0f;
};

struct CameraData {
    bool valid = false;
    math::Vec3 position{};
    float yaw = 0.0f;
    float pitch = 0.0f;
    float fov = 68.0f;
    float aspect = 16.0f / 9.0f;
    float viewProj[16]{};
};

class MonoHelper {
public:
    explicit MonoHelper(ProcessReader& reader);

    bool initialize();
    void reset();
    bool isInitialized() const { return initialized_; }

    // Reads active entities from HealthComponent.ActiveEntities and live camera data via ThirdPersonMotor -> ThirdPersonCamera.
    bool updateSnapshot(std::vector<EntityData>& outEntities, CameraData& outCamera, math::Vec3& outPlayerPos);

    // Walks native Unity::Transform->TransformHierarchy parent chain to compute world position.
    bool readTransformPos(uintptr_t nativeTr, math::Vec3& outPos) const;

    // Extracts all body-part hitboxes and articulated joints from BuildHumanoidTargetMesh hierarchy.
    bool readBodyParts(uintptr_t nativeHeadTr, BodySkeleton& outSkel, math::Vec3& outFootPos, math::Vec3& outHeadPos) const;

    // Reads owning GameObject from a native Component and returns its root Transform (compArr[0]).
    uintptr_t getGameObjectRootTransform(uintptr_t nativeComp) const;

private:
    struct CachedEntityMeta {
        std::string name;
        uintptr_t nativeHc = 0;
        uintptr_t rootTr = 0;
        uintptr_t nativeHeadTr = 0;
        uint8_t isPlayer = 0;
        uint8_t isTrainingDummy = 0;
        uint8_t refreshTicks = 0;
    };

    uintptr_t findClassInImage(uintptr_t image, const char* targetName) const;
    uintptr_t getStaticFieldData(uintptr_t klass) const;
    uintptr_t findThirdPersonMotorOnPlayer(uintptr_t nativePlayerHc) const;
    bool readCameraFromMotor(uintptr_t tpMotorManaged, CameraData& outCamera) const;

    ProcessReader& proc_;
    bool initialized_ = false;
    uintptr_t monoBase_ = 0;
    uintptr_t rootDomain_ = 0;
    int32_t domainId_ = 0;
    uintptr_t csharpImage_ = 0;
    uintptr_t hcClass_ = 0;
    uintptr_t hcStaticData_ = 0;
    uintptr_t tpMotorClass_ = 0;
    mutable uintptr_t cachedNativeCam_ = 0;
    mutable uintptr_t cachedTpCamManaged_ = 0;
    std::unordered_map<uintptr_t, CachedEntityMeta> entityCache_;
};
