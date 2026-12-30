#include "framework.h"
#include "Objects/Utils/VehicleHelpers.h"

#include "Game/Animation/Animation.h"
#include "Game/collision/collide_item.h"
#include "Game/collision/collide_room.h"
#include "Game/collision/Point.h"
#include "Game/collision/sphere.h"
#include "Game/effects/simple_particle.h"
#include "Game/effects/Splash.h"
#include "Game/effects/Streamer.h"
#include "Game/effects/tomb4fx.h"
#include "Game/Hud/Hud.h"
#include "Game/Lara/lara_flare.h"
#include "Game/Lara/lara_helpers.h"
#include "Game/Lara/lara_struct.h"
#include "Game/room.h"
#include "Game/Setup.h"
#include "Game/StaticMesh.h"
#include "Math/Random.h"
#include "Scripting/Include/ScriptInterfaceGame.h"
#include "Scripting/Internal/TEN/Properties/PropertyHandler.h"
#include "Scripting/Internal/TEN/Properties/PropertyNames.h"
#include "Specific/trutils.h"
#include "Sound/sound.h"
#include "Specific/Input/Input.h"

using namespace TEN::Animation;
using namespace TEN::Collision::Point;
using namespace TEN::Collision::Sphere;
using namespace TEN::Effects::Splash;
using namespace TEN::Effects::Streamer;
using namespace TEN::Hud;
using namespace TEN::Input;
using namespace TEN::Math;
using namespace TEN::Utils;

namespace TEN::Entities::Vehicles
{
	constexpr auto VEHICLE_BASE_HEIGHT = CLICK(2);
	constexpr auto VEHICLE_FULL_HEIGHT = CLICK(3);
	constexpr auto VEHICLE_COLLISION_MARGIN_MULTIPLIER = 1.2f;

	enum class VehicleWakeEffectTag
	{
		FrontLeft,
		FrontRight,
		BackLeft,
		BackRight
	};

	VehicleMountType GetVehicleMountType(ItemInfo* vehicleItem, ItemInfo* laraItem, CollisionInfo* coll, std::vector<VehicleMountType> allowedMountTypes, float maxDistance2D, float maxVerticalDistance)
	{
		auto* lara = GetLaraInfo(laraItem);

		// Assess vehicle usability.
		if (vehicleItem->Flags & IFLAG_INVISIBLE)
			return VehicleMountType::None;

		// Assess hand status.
		if (lara->Control.HandStatus != HandStatus::Free)
			return VehicleMountType::None;

		// Assess vertical distance to vehicle.
		if (abs(laraItem->Pose.Position.y - vehicleItem->Pose.Position.y) > maxVerticalDistance)
			return VehicleMountType::None;

		// Do interaction highlight before bounds testing to give player more visual tolerance.
		g_Hud.InteractionHighlighter.Test(*laraItem, *vehicleItem);

		// Assess 2D distance to vehicle.
		float distance2D = Vector2::Distance(
			Vector2(laraItem->Pose.Position.x, laraItem->Pose.Position.z),
			Vector2(vehicleItem->Pose.Position.x, vehicleItem->Pose.Position.z));
		if (distance2D > maxDistance2D)
			return VehicleMountType::None;

		// Assess object collision.
		if (!TestBoundsCollide(vehicleItem, laraItem, coll->Setup.Radius * VEHICLE_COLLISION_MARGIN_MULTIPLIER) || !HandleItemSphereCollision(*vehicleItem, *laraItem))
			return VehicleMountType::None;

		bool hasInputAction = IsHeld(In::Action);

		// Vehicles may have shifted bounds, so use OBB center for mount type assessment instead of position.
		auto vehicleCenter = vehicleItem->GetObb().Center;
		vehicleCenter.y = vehicleItem->Pose.Position.y;

		short deltaHeadingAngle = vehicleItem->Pose.Orientation.y - laraItem->Pose.Orientation.y;
		short angleBetweenPositions = vehicleItem->Pose.Orientation.y - Geometry::GetOrientToPoint(laraItem->Pose.Position.ToVector3(), vehicleCenter).y;
		bool onCorrectSide = abs(deltaHeadingAngle - angleBetweenPositions) < ANGLE(45.0f);

		// Assess mount types allowed for vehicle.
		for (auto mountType : allowedMountTypes)
		{
			switch (mountType)
			{
			case VehicleMountType::LevelStart:
				if (!laraItem->Animation.Velocity.z &&
					!laraItem->Animation.Velocity.y &&
					laraItem->Pose.Position == vehicleItem->Pose.Position)
				{
					break;
				}

				continue;

			case VehicleMountType::Front:
				if (hasInputAction &&
					(deltaHeadingAngle > ANGLE(135.0f) || deltaHeadingAngle < -ANGLE(135.0f)) &&
					onCorrectSide &&
					!laraItem->Animation.IsAirborne)
				{
					break;
				}

				continue;

			case VehicleMountType::Back:
				if (hasInputAction &&
					abs(deltaHeadingAngle) < ANGLE(45.0f) &&
					onCorrectSide &&
					!laraItem->Animation.IsAirborne)
				{
					break;
				}

				continue;

			case VehicleMountType::Left:
				if (hasInputAction &&
					deltaHeadingAngle > -ANGLE(135.0f) && deltaHeadingAngle < -ANGLE(45.0f) &&
					onCorrectSide &&
					!laraItem->Animation.IsAirborne)
				{
					break;
				}

				continue;

			case VehicleMountType::Right:
				if (hasInputAction &&
					deltaHeadingAngle > ANGLE(45.0f) && deltaHeadingAngle < ANGLE(135.0f) &&
					onCorrectSide &&
					!laraItem->Animation.IsAirborne)
				{
					break;
				}

				continue;

			case VehicleMountType::Jump:
				if (laraItem->Animation.IsAirborne &&
					laraItem->Animation.Velocity.y > 0 &&
					laraItem->Pose.Position.y < vehicleItem->Pose.Position.y)
				{
					break;
				}

				continue;

			default:
				return VehicleMountType::None;
			}

			// Re-evaluate mount type after the callback which may have intercepted the input (e.g. for vehicle keys check).
			auto oldHandStatus = lara->Control.HandStatus;
			g_GameScript->OnVehicleEnter(vehicleItem->Index, false);
			bool mountCanceled = (mountType != VehicleMountType::LevelStart && lara->Control.HandStatus != HandStatus::Free);
			lara->Control.HandStatus = oldHandStatus;
			
			if (mountCanceled)
				return VehicleMountType::None;

			return mountType;
		}

		return VehicleMountType::None;
	}

	int GetVehicleHeight(ItemInfo* vehicleItem, int forward, int right, bool clamp, Vector3i* pos)
	{
		float sinX = phd_sin(vehicleItem->Pose.Orientation.x);
		float sinY = phd_sin(vehicleItem->Pose.Orientation.y);
		float cosY = phd_cos(vehicleItem->Pose.Orientation.y);
		float sinZ = phd_sin(vehicleItem->Pose.Orientation.z);

		pos->x = vehicleItem->Pose.Position.x + (forward * sinY) + (right * cosY);
		pos->y = vehicleItem->Pose.Position.y - (forward * sinX) + (right * sinZ);
		pos->z = vehicleItem->Pose.Position.z + (forward * cosY) - (right * sinY);

		// Get collision a bit higher to be able to detect bridges.
		auto probe = GetPointCollision(Vector3i(pos->x, pos->y - VEHICLE_BASE_HEIGHT, pos->z), vehicleItem->RoomNumber);

		if (pos->y < probe.GetCeilingHeight() || probe.GetCeilingHeight() == NO_HEIGHT)
			return NO_HEIGHT;

		if (pos->y > probe.GetFloorHeight() && clamp)
			pos->y = probe.GetFloorHeight();

		// Prevent vehicle from glitching into crawlspaces. This may cause a deadlock on sloped crawlspaces leading
		// to the room below, but this behaviour is still more correct than glitching the vehicle into it.

		auto headroom = probe.GetFloorHeight() - probe.GetCeilingHeight();
		if ((pos->y - VEHICLE_FULL_HEIGHT) < probe.GetCeilingHeight() && headroom <= VEHICLE_BASE_HEIGHT)
			return probe.GetFloorHeight() - CLICK(1.5f); // Using NO_HEIGHT here may result in deadlocks.

		return probe.GetFloorHeight();
	}

	int GetVehicleWaterHeight(ItemInfo* vehicleItem, int forward, int right, bool clamp, Vector3i* pos)
	{
		auto rotMatrix = vehicleItem->Pose.Orientation.ToRotationMatrix();
		auto tMatrix = Matrix::CreateTranslation(vehicleItem->Pose.Position.ToVector3());
		auto world = rotMatrix * tMatrix;

		auto point = Vector3(right, 0, forward);
		point = Vector3::Transform(point, world);
		*pos = Vector3i(point);

		auto pointColl = GetPointCollision(*pos, vehicleItem->RoomNumber);
		int height = GetPointCollision(Vector3i(pos->x, pos->y, pos->z), pointColl.GetRoomNumber()).GetWaterTopHeight();

		if (height == NO_HEIGHT)
		{
			height = pointColl.GetFloorHeight();
			if (height == NO_HEIGHT)
				return height;
		}

		height -= 5;

		if (pos->y > height && clamp)
			pos->y = height;

		return height;
	}

	void DoVehicleCollision(ItemInfo* vehicleItem, int radius)
	{
		CollisionInfo coll = {};
		coll.Setup.Radius = radius * 0.8f; // HACK: Most vehicles use radius larger than needed.
		coll.Setup.UpperCeilingBound = MAX_HEIGHT; // HACK: this needs to be set to prevent GCI result interference.
		coll.Setup.PrevPosition = vehicleItem->Pose.Position;
		coll.Setup.EnableObjectPush = true;

		DoObjectCollision(vehicleItem, &coll);
	}

	// Returns how deep the vehicle's rectangle reaches into the static it is deepest in (0 if none), and the shift out of that one.
	static float GetVehicleStaticOverlap(const ItemInfo& vehicleItem, const Pose& pose, int front, int side, Vector2& shift)
	{
		constexpr auto TOLERANCE = 1.0f; // Positions are integers.

		auto getAxes = [](short angle)
		{
			float sinY = phd_sin(angle);
			float cosY = phd_cos(angle);
			return std::array<Vector2, 2>{ Vector2(cosY, -sinY), Vector2(sinY, cosY) };
		};

		const auto& vehicleBounds = GetFrame(vehicleItem).BoundingBox;
		auto vehicleAxes = getAxes(pose.Orientation.y);

		float deepest = 0.0f;
		for (int roomNumber : g_Level.Rooms[vehicleItem.RoomNumber].NeighborRoomNumbers)
		{
			const auto& room = g_Level.Rooms[roomNumber];
			if (!room.Active())
				continue;

			for (const auto& staticObj : room.mesh)
			{
				if (!(staticObj.Flags & StaticMeshFlags::SM_VISIBLE) || !(staticObj.Flags & StaticMeshFlags::SM_COLLISION))
					continue;

				// Shatterable statics must not stop the vehicle before DoVehicleCollision() shatters them.
				if (Statics[staticObj.Slot].shatterType != ShatterType::None)
					continue;

				if (Vector3i::Distance(staticObj.Pose.Position, pose.Position) >= COLLISION_CHECK_DISTANCE)
					continue;

				const auto& bounds = GetBoundsAccurate(staticObj, false);
				if (bounds.GetExtents() == Vector3::Zero)
					continue;

				if ((staticObj.Pose.Position.y + bounds.Y2) <= (pose.Position.y + vehicleBounds.Y1) ||
					(staticObj.Pose.Position.y + bounds.Y1) >= (pose.Position.y + vehicleBounds.Y2))
				{
					continue;
				}

				// Test the axes of both rectangles. The shortest way out is along the one with the least overlap.
				auto staticAxes = getAxes(staticObj.Pose.Orientation.y);
				auto extents = Vector2(bounds.X2 - bounds.X1, bounds.Z2 - bounds.Z1) / 2;
				auto offset =
					Vector2(pose.Position.x - staticObj.Pose.Position.x, pose.Position.z - staticObj.Pose.Position.z) -
					(staticAxes[0] * ((bounds.X1 + bounds.X2) / 2.0f)) - (staticAxes[1] * ((bounds.Z1 + bounds.Z2) / 2.0f));

				float overlap = FLT_MAX;
				auto way = Vector2::Zero;
				for (const auto& axis : { vehicleAxes[0], vehicleAxes[1], staticAxes[0], staticAxes[1] })
				{
					float reach =
						(side * abs(vehicleAxes[0].Dot(axis))) + (front * abs(vehicleAxes[1].Dot(axis))) +
						(extents.x * abs(staticAxes[0].Dot(axis))) + (extents.y * abs(staticAxes[1].Dot(axis)));
					float distance = offset.Dot(axis);

					if ((reach - abs(distance)) < overlap)
					{
						overlap = reach - abs(distance);
						way = (distance < 0.0f) ? -axis : axis;
					}
				}

				if (overlap > TOLERANCE && overlap > deepest)
				{
					deepest = overlap;
					shift = way * (overlap + TOLERANCE);
				}
			}
		}

		return deepest;
	}

	// Keeps the whole rectangle of a vehicle out of statics, as opposed to DoVehicleCollision() which only tests a radius around its center.
	// prevPose is the pose before the vehicle moved and turned.
	void DoVehicleStaticCollision(ItemInfo* vehicleItem, const Pose& prevPose, int front, int side)
	{
		constexpr auto SHIFT_COUNT_MAX = 8;

		auto shift = Vector2::Zero;
		auto pose = vehicleItem->Pose;
		float movedOverlap = GetVehicleStaticOverlap(*vehicleItem, pose, front, side, shift);
		if (movedOverlap == 0.0f)
			return;

		float overlap = movedOverlap;
		for (int i = 0; i < SHIFT_COUNT_MAX && overlap != 0.0f; i++)
		{
			pose.Position.x += (int)round(shift.x);
			pose.Position.z += (int)round(shift.y);
			overlap = GetVehicleStaticOverlap(*vehicleItem, pose, front, side, shift);
		}

		// Accept the shift only if it leads neither into a wall nor over an edge.
		int floorHeight = GetPointCollision(*vehicleItem).GetFloorHeight();
		int shiftedFloorHeight = GetPointCollision(pose.Position, vehicleItem->RoomNumber).GetFloorHeight();
		if (overlap == 0.0f && abs(shiftedFloorHeight - floorHeight) <= CLICK(1))
		{
			vehicleItem->Pose = pose;
			return;
		}

		// No place beside the statics; take the move back, unless it led out of them.
		if (movedOverlap > GetVehicleStaticOverlap(*vehicleItem, prevPose, front, side, shift))
		{
			vehicleItem->Pose.Position.x = prevPose.Position.x;
			vehicleItem->Pose.Position.z = prevPose.Position.z;
			vehicleItem->Pose.Orientation.y = prevPose.Orientation.y;
		}
	}

	int DoVehicleWaterMovement(ItemInfo* vehicleItem, ItemInfo* laraItem, int currentVelocity, int radius, short* turnRate, const Vector3& wakeOffset)
	{
		auto point = GetPointCollision(*vehicleItem);

		if (point.GetWaterSurfaceHeight() == NO_HEIGHT || point.GetWaterSurfaceHeight() > vehicleItem->Pose.Position.y)
			return currentVelocity;

		int waterDepth = point.GetWaterBottomHeight();

		// HACK: Sometimes quadbike test position may end up under non-portal ceiling block.
		// GetWaterDepth returns DEEP_WATER constant in that case, which is too large for our needs.
		if (waterDepth == DEEP_WATER)
			waterDepth = VEHICLE_WATER_HEIGHT_MAX;

		if (waterDepth <= VEHICLE_WATER_HEIGHT_MAX)
		{
			int bottomRoomNumber = FindRoomNumber(vehicleItem->Pose.Position, vehicleItem->RoomNumber, true);
			bool isWater = TestEnvironment(ENV_FLAG_WATER, bottomRoomNumber);

			if (currentVelocity != 0)
			{
				auto coeff = isWater ? VEHICLE_WATER_VELOCITY_COEFF : VEHICLE_SWAMP_VELOCITY_COEFF;
				currentVelocity -= std::copysign(currentVelocity * ((waterDepth / VEHICLE_WATER_HEIGHT_MAX) / coeff), currentVelocity);

				if (TEN::Math::Random::GenerateInt(0, 32) > 28)
				{
					auto wadePose = Pose(vehicleItem->Pose.Position);
					SoundEffect(SFX_TR4_LARA_WADE, &wadePose, SoundEnvironment::Land, isWater ? 0.8f : 0.7f);
				}

				if (isWater && PropertyHandler::Get(vehicleItem, PropName_VehicleWake, true))
				{
					int waterHeight = GetPointCollision(*vehicleItem).GetWaterTopHeight();
					SpawnVehicleWake(*vehicleItem, wakeOffset, waterHeight);
				}
			}

			if (*turnRate)
			{
				auto coeff = isWater ? VEHICLE_WATER_TURN_RATE_COEFF : VEHICLE_SWAMP_TURN_RATE_COEFF;
				*turnRate -= *turnRate * ((waterDepth / VEHICLE_WATER_HEIGHT_MAX) / coeff);
			}
		}
		else
		{
			int waterHeight = vehicleItem->Pose.Position.y - GetPointCollision(*vehicleItem).GetWaterTopHeight();

			if (waterDepth > VEHICLE_WATER_HEIGHT_MAX && waterHeight > VEHICLE_WATER_HEIGHT_MAX)
			{
				ExplodeVehicle(laraItem, vehicleItem);
			}
			else if (TEN::Math::Random::GenerateInt(0, 32) > 25)
			{
				Splash(vehicleItem);
			}
		}

		return currentVelocity;
	}

	// TODO: Allow flares on every vehicle and see how that works. Boats already allowed them originally.
	void DoVehicleFlareDiscard(ItemInfo* laraItem)
	{
		auto* lara = GetLaraInfo(laraItem);

		if (lara->Control.Weapon.GunType == LaraWeaponType::Flare)
		{
			CreateFlare(*laraItem, ID_FLARE_ITEM, false);
			UndrawFlareMeshes(*laraItem);
			lara->Control.Weapon.GunType = LaraWeaponType::None;
			lara->Control.Weapon.RequestGunType = LaraWeaponType::None;
			lara->Flare.ControlLeft = false;
		}
	}

	// TODO: This is a copy-pase of the player version, but I may need a different method for vehicles.
	short ModulateVehicleTurnRate(short turnRate, short accelRate, short minTurnRate, short maxTurnRate, float axisCoeff)
	{
		int sign = std::copysign(1, axisCoeff);
		short minTurnRateNormalized = minTurnRate * abs(axisCoeff);
		short maxTurnRateNormalized = maxTurnRate * abs(axisCoeff);

		short newTurnRate = (turnRate + (accelRate * sign)) * sign;
		newTurnRate = std::clamp(newTurnRate, minTurnRateNormalized, maxTurnRateNormalized);
		return newTurnRate * sign;
	}

	void ModulateVehicleTurnRateX(short* turnRate, short accelRate, short minTurnRate, short maxTurnRate)
	{
		*turnRate = ModulateVehicleTurnRate(*turnRate, accelRate, minTurnRate, maxTurnRate, -AxisMap[AxisID::Move].y);
	}

	void ModulateVehicleTurnRateY(short* turnRate, short accelRate, short minTurnRate, short maxTurnRate)
	{
		*turnRate = ModulateVehicleTurnRate(*turnRate, accelRate, minTurnRate, maxTurnRate, AxisMap[AxisID::Move].x);
	}
	
	void ModulateVehicleLean(ItemInfo* vehicleItem, short baseRate, short maxAngle)
	{
		float axisCoeff = AxisMap[AxisID::Move].x;
		int sign = copysign(1, axisCoeff);
		short maxAngleNormalized = maxAngle * axisCoeff;
		vehicleItem->Pose.Orientation.z += std::min<short>(baseRate, abs(maxAngleNormalized - vehicleItem->Pose.Orientation.z) / 3) * sign;
	}

	void ResetVehicleLean(ItemInfo* vehicleItem, float rate)
	{
		if (abs(vehicleItem->Pose.Orientation.z) > ANGLE(0.1f))
			vehicleItem->Pose.Orientation.z += vehicleItem->Pose.Orientation.z / -rate;
		else
			vehicleItem->Pose.Orientation.z = 0;
	}

	static std::pair<Vector3, Vector3> GetVehicleWakePositions(const ItemInfo& vehicleItem, const Vector3& relOffset, int waterHeight,
															   bool isUnderwater, bool isMovingForward)
	{
		constexpr auto HEIGHT_OFFSET_ON_WATER = (int)BLOCK(1 / 32.0f);
		
		waterHeight -= HEIGHT_OFFSET_ON_WATER;

		int vPos = isUnderwater ? vehicleItem.Pose.Position.y : waterHeight;
		auto posBase = Vector3(vehicleItem.Pose.Position.x, vPos, vehicleItem.Pose.Position.z);
		auto orient = isUnderwater ? vehicleItem.Pose.Orientation : EulerAngles(0, vehicleItem.Pose.Orientation.y, 0);
		auto rotMatrix = orient.ToRotationMatrix();

		// Calculate relative offsets.
		// NOTE: X and Z offsets are flipped accordingly.
		auto relOffsetLeft = Vector3(-relOffset.x, relOffset.y, isMovingForward ? relOffset.z : -relOffset.z);
		auto relOffsetRight = Vector3(relOffset.x, relOffset.y, isMovingForward ? relOffset.z : -relOffset.z);

		// Calculate positions.
		auto posLeft = posBase + Vector3::Transform(relOffsetLeft, rotMatrix);
		auto posRight = posBase + Vector3::Transform(relOffsetRight, rotMatrix);

		// Clamp vertical positions to water surface.
		posLeft.y = (posLeft.y < waterHeight) ? waterHeight : posLeft.y;
		posRight.y = (posRight.y < waterHeight) ? waterHeight : posRight.y;

		// Return left and right positions in pair.
		return std::pair(posLeft, posRight);
	}

	void SpawnVehicleWake(const ItemInfo& vehicleItem, const Vector3& relOffset, int waterHeight, bool isUnderwater)
	{
		constexpr auto COLOR_START		   = Color(0.75f, 0.75f, 0.75f, 0.75f);
		constexpr auto COLOR_END		   = Color(0.0f, 0.0f, 0.0f, 0.0f);
		constexpr auto LIFE_MAX			   = 2.5f;
		constexpr auto VEL_ABS			   = 4.0f;
		constexpr auto EXP_RATE_ON_WATER   = 6.0f;
		constexpr auto EXP_RATE_UNDERWATER = 1.5f;

		Color wakeStartColor = PropertyHandler::Get(vehicleItem, PropName_VehicleWakeStartColor, ScriptColor(COLOR_START));
		Color wakeEndColor = PropertyHandler::Get(vehicleItem, PropName_VehicleWakeEndColor, ScriptColor(COLOR_END));

		// Vehicle is out of water; return early.
		if (waterHeight == NO_HEIGHT)
			return;

		bool isMovingForward = (vehicleItem.Animation.Velocity.z >= 0.0f);

		// Determine tags.
		auto tagLeft = isMovingForward ? VehicleWakeEffectTag::FrontLeft : VehicleWakeEffectTag::BackLeft;
		auto tagRight = isMovingForward ? VehicleWakeEffectTag::FrontRight : VehicleWakeEffectTag::BackRight;

		// Determine key parameters.
		auto positions = GetVehicleWakePositions(vehicleItem, relOffset, waterHeight, isUnderwater, isMovingForward);
		auto dir = -vehicleItem.Pose.Orientation.ToDirection();
		short orient2D = isUnderwater ? vehicleItem.Pose.Orientation.z : 0;
		float life = isUnderwater ? (LIFE_MAX / 2) : LIFE_MAX;
		float vel = isMovingForward ? VEL_ABS : -VEL_ABS;
		float expRate = isUnderwater ? EXP_RATE_UNDERWATER : EXP_RATE_ON_WATER;

		// Spawn left wake.
		StreamerEffect.Spawn(
			vehicleItem.Index, (int)tagLeft,
			positions.first, dir, orient2D, wakeStartColor, wakeEndColor,
			0.0f, life, vel, expRate, 0,
			StreamerFeatherMode::Right, BlendMode::Additive);

		// Spawn right wake.
		StreamerEffect.Spawn(
			vehicleItem.Index, (int)tagRight,
			positions.second, dir, orient2D, wakeStartColor, wakeEndColor,
			0.0f, life, vel, expRate, 0,
			StreamerFeatherMode::Left, BlendMode::Additive);
	}

	void HandleVehicleSpeedometer(float vel, float velMax)
	{
		float value = abs(vel / velMax);
		g_Hud.Speedometer.UpdateValue(value);
	}

	void TriggerVehicleSplash(ItemInfo* vehicleItem, float fallVelocity, float splashRadius)
	{
		auto pointColl = GetPointCollision(*vehicleItem);
		int room = pointColl.GetRoomNumber();

		int waterHeight = GetPointCollision(vehicleItem->Pose.Position, room).GetWaterTopHeight();
		if (waterHeight == NO_HEIGHT)
			return;

		// Spawn a splash at the water's surface proportional to the fall velocity, mimicking the
		// large splash legacy TR3 boats produced when dropped from a winch into the water.
		SplashSetup.Position = Vector3(vehicleItem->Pose.Position.x, waterHeight - 1, vehicleItem->Pose.Position.z);
		SplashSetup.SplashPower = fallVelocity * 4.0f;
		SplashSetup.InnerRadius = splashRadius;
		SetupSplash(&SplashSetup, room);
	}

	void UpdateVehicleRoom(ItemInfo* vehicleItem, ItemInfo* laraItem, int currentRoomNumber)
	{
		if (vehicleItem == nullptr)
			return;

		if (currentRoomNumber == NO_VALUE)
			currentRoomNumber = vehicleItem->RoomNumber;

		auto finalPos = vehicleItem->Pose.Position;
		finalPos.y -= VEHICLE_BASE_HEIGHT;

		auto roomNumber = FindRoomNumber(finalPos, currentRoomNumber, true);
		if (roomNumber != currentRoomNumber)
			currentRoomNumber = roomNumber;

		if (currentRoomNumber != vehicleItem->RoomNumber)
		{
			ItemNewRoom(vehicleItem->Index, currentRoomNumber);

			if (laraItem != nullptr)
				ItemNewRoom(laraItem->Index, currentRoomNumber);
		}
	}
}
