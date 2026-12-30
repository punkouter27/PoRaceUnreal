#include "RaceAudienceSpider.h"

#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "NNEModelData.h"
#include "RaceNames.h"
#include "RaceSha256.h"
#include "RaceThirdParty.h"
RACE_MUJOCO_INCLUDES_START
#include "MuJoCo/Utils/MjUtils.h"
RACE_MUJOCO_INCLUDES_END
#include <cmath>
#include <cstring>

namespace
{
	constexpr double kSpiderHomeZ = 0.179;
	constexpr double kSpiderGaitPeriodS = 0.8;
	constexpr const char* kSpiderRoleJoints[UniteContract_audience_spider8::kNRoles] = {
		"l1_coxa", "l1_femur", "l1_tibia",
		"l2_coxa", "l2_femur", "l2_tibia",
		"l3_coxa", "l3_femur", "l3_tibia",
		"l4_coxa", "l4_femur", "l4_tibia",
		"r1_coxa", "r1_femur", "r1_tibia",
		"r2_coxa", "r2_femur", "r2_tibia",
		"r3_coxa", "r3_femur", "r3_tibia",
		"r4_coxa", "r4_femur", "r4_tibia"
	};
	constexpr const char* kSpiderRoleActuators[UniteContract_audience_spider8::kNRoles] = {
		"act_l1_coxa", "act_l1_femur", "act_l1_tibia",
		"act_l2_coxa", "act_l2_femur", "act_l2_tibia",
		"act_l3_coxa", "act_l3_femur", "act_l3_tibia",
		"act_l4_coxa", "act_l4_femur", "act_l4_tibia",
		"act_r1_coxa", "act_r1_femur", "act_r1_tibia",
		"act_r2_coxa", "act_r2_femur", "act_r2_tibia",
		"act_r3_coxa", "act_r3_femur", "act_r3_tibia",
		"act_r4_coxa", "act_r4_femur", "act_r4_tibia"
	};

	static TMap<FString, TWeakObjectPtr<UNNEModelData>> GSharedSpiderModelData;
	static TMap<FString, FRaceBrain> GSharedSpiderBrains;

	FString SpiderFullPath(const FString& Rel)
	{
		return FPaths::IsRelative(Rel) ? FPaths::ConvertRelativePathToFull(FPaths::Combine(FPaths::ProjectDir(), Rel)) : Rel;
	}

	FString SpiderJsonStr(const FJsonObject& O, const TCHAR* Key)
	{
		FString V;
		return O.TryGetStringField(Key, V) ? V : FString();
	}

	FString SpiderSidecarPathFor(const FString& OnnxFullPath)
	{
		return FPaths::ChangeExtension(OnnxFullPath, TEXT("json"));
	}

	FString SpiderCardPathFor(const FString& OnnxFullPath)
	{
		return FPaths::ChangeExtension(OnnxFullPath, TEXT("training.json"));
	}
}

ARaceAudienceSpider::ARaceAudienceSpider()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	for (int32 i = 0; i < UniteContract_audience_spider8::kNRoles; ++i)
	{
		RoleQ[i] = RoleV[i] = RoleCtrl[i] = -1;
		Targets[i] = UniteContract_audience_spider8::kRoleDefaults[i];
	}
	std::memset(Obs, 0, sizeof(Obs));
	std::memset(Action, 0, sizeof(Action));
	std::memset(PrevAction, 0, sizeof(PrevAction));
}

void ARaceAudienceSpider::ConfigureForTrack(const FVector2D& InStartPosMj, double InStartYawRad, const FString& InBrainOnnxPath)
{
	StartPosMj = InStartPosMj;
	StartYawRad = InStartYawRad;
	if (!InBrainOnnxPath.IsEmpty())
	{
		BrainOnnxPath = InBrainOnnxPath;
	}
	if (bReady && Model && Data)
	{
		ResetPoseToStart();
		SyncVisuals();
	}
}

void ARaceAudienceSpider::BeginPlay()
{
	Super::BeginPlay();
	SetActorTransform(FTransform::Identity);

	FString CmdBrain;
	if (FParse::Value(FCommandLine::Get(), TEXT("AudienceSpiderBrain="), CmdBrain) && !CmdBrain.IsEmpty())
	{
		BrainOnnxPath = CmdBrain;
	}

	FString Err;
	if (!InitMuJoCo(Err))
	{
		StatusLine = FString::Printf(TEXT("audience_spider8 init failed: %s"), *Err);
		UE_LOG(LogRace, Error, TEXT("[AudienceSpider] %s"), *StatusLine);
		return;
	}

	const FString FullBrain = SpiderFullPath(BrainOnnxPath);
	FString PolicyErr;
	if (!VerifyAndLoadPolicy(FullBrain, PolicyErr))
	{
		StatusLine = FString::Printf(TEXT("audience_spider8 policy refused: %s"), *PolicyErr);
		UE_LOG(LogRace, Error, TEXT("[AudienceSpider] %s"), *StatusLine);
	}
	else
	{
		StatusLine = FString::Printf(TEXT("%s (audience_spider8, 115->24, PORTABLE, %s)"),
			*BrainName, UTF8_TO_TCHAR(UniteContract_audience_spider8::kInterfaceSha256_16));
		UE_LOG(LogRace, Display, TEXT("[AudienceSpider] ready: %s"), *StatusLine);
	}

	BuildVisuals();
	SyncVisuals();
	bReady = true;
}

void ARaceAudienceSpider::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Brain = FRaceBrain();
	ModelData = nullptr;
	if (Data) { mj_deleteData(Data); Data = nullptr; }
	if (Model) { mj_deleteModel(Model); Model = nullptr; }
	Super::EndPlay(EndPlayReason);
}

bool ARaceAudienceSpider::InitMuJoCo(FString& OutError)
{
	const FString CreaturePath = SpiderFullPath(CreatureXmlPath);
	FString CreatureXml;
	if (!FFileHelper::LoadFileToString(CreatureXml, *CreaturePath))
	{
		OutError = FString::Printf(TEXT("missing creature XML at %s"), *CreaturePath);
		return false;
	}

	const FString HostXml = TEXT(
		"<mujoco model=\"porace_audience_spider8\">\n"
		"  <compiler angle=\"radian\" autolimits=\"true\"/>\n"
		"  <include file=\"creature.xml\"/>\n"
		"  <option timestep=\"0.005\" integrator=\"implicitfast\" cone=\"pyramidal\" solver=\"Newton\" jacobian=\"auto\""
		" iterations=\"100\" ls_iterations=\"50\" impratio=\"1\" tolerance=\"1e-8\" gravity=\"0 0 -9.81\"/>\n"
		"  <worldbody>\n"
		"    <geom name=\"floor\" type=\"plane\" size=\"0 0 0.05\" friction=\"0.6 0.005 0.0001\""
		" condim=\"3\" priority=\"1\" solref=\"0.02 1\" solimp=\"0.9 0.95 0.001 0.5 2\"/>\n"
		"  </worldbody>\n"
		"</mujoco>\n");

	FTCHARToUTF8 CreatureUtf8(*CreatureXml);
	FTCHARToUTF8 HostUtf8(*HostXml);

	mjVFS Vfs;
	mj_defaultVFS(&Vfs);
	const int32 AddCreature = mj_addBufferVFS(&Vfs, "creature.xml", CreatureUtf8.Get(), CreatureUtf8.Length());
	const int32 AddHost = mj_addBufferVFS(&Vfs, "host.xml", HostUtf8.Get(), HostUtf8.Length());
	if (AddCreature != 0 || AddHost != 0)
	{
		mj_deleteVFS(&Vfs);
		OutError = TEXT("mj_addBufferVFS failed while staging creature.xml / host.xml");
		return false;
	}

	char ErrBuf[1024] = {};
	Model = mj_loadXML("host.xml", &Vfs, ErrBuf, sizeof(ErrBuf));
	mj_deleteVFS(&Vfs);
	if (!Model)
	{
		OutError = FString::Printf(TEXT("mj_loadXML failed: %s"), UTF8_TO_TCHAR(ErrBuf));
		return false;
	}
	Data = mj_makeData(Model);
	if (!Data)
	{
		OutError = TEXT("mj_makeData returned null");
		return false;
	}

	RootBodyId = mj_name2id(Model, mjOBJ_BODY, "thorax");
	if (RootBodyId < 0 || Model->body_jntnum[RootBodyId] <= 0 || Model->jnt_type[Model->body_jntadr[RootBodyId]] != mjJNT_FREE)
	{
		OutError = TEXT("audience_spider8 root body 'thorax' with freejoint not found");
		return false;
	}
	const int32 RootJnt = Model->body_jntadr[RootBodyId];
	RootQ = Model->jnt_qposadr[RootJnt];
	RootV = Model->jnt_dofadr[RootJnt];

	for (int32 i = 0; i < UniteContract_audience_spider8::kNRoles; ++i)
	{
		const int32 j = mj_name2id(Model, mjOBJ_JOINT, kSpiderRoleJoints[i]);
		const int32 a = mj_name2id(Model, mjOBJ_ACTUATOR, kSpiderRoleActuators[i]);
		if (j < 0 || a < 0)
		{
			OutError = FString::Printf(TEXT("missing joint/actuator for role %d (%s)"), i, UTF8_TO_TCHAR(kSpiderRoleJoints[i]));
			return false;
		}
		RoleQ[i] = Model->jnt_qposadr[j];
		RoleV[i] = Model->jnt_dofadr[j];
		RoleCtrl[i] = a;
	}

	ResetPoseToStart();
	UE_LOG(LogRace, Display, TEXT("[AudienceSpider] MuJoCo %s loaded audience_spider8 (nbody=%d ngeom=%d nu=%d timestep=%.4f)"),
		UTF8_TO_TCHAR(mj_versionString()), (int32)Model->nbody, (int32)Model->ngeom, (int32)Model->nu, Model->opt.timestep);
	return true;
}

void ARaceAudienceSpider::ResetPoseToStart()
{
	mj_resetData(Model, Data);
	Data->qpos[RootQ + 0] = StartPosMj.X;
	Data->qpos[RootQ + 1] = StartPosMj.Y;
	Data->qpos[RootQ + 2] = kSpiderHomeZ;
	Data->qpos[RootQ + 3] = std::cos(StartYawRad * 0.5);
	Data->qpos[RootQ + 4] = 0.0;
	Data->qpos[RootQ + 5] = 0.0;
	Data->qpos[RootQ + 6] = std::sin(StartYawRad * 0.5);
	for (int32 i = 0; i < UniteContract_audience_spider8::kNRoles; ++i)
	{
		Targets[i] = UniteContract_audience_spider8::kRoleDefaults[i];
	}
	std::memset(Obs, 0, sizeof(Obs));
	std::memset(Action, 0, sizeof(Action));
	std::memset(PrevAction, 0, sizeof(PrevAction));
	AccumulatorS = 0.0;
	GaitPhase = 0.0;
	PhysicsStepCount = 0;
	mj_forward(Model, Data);
}

bool ARaceAudienceSpider::VerifyAndLoadPolicy(const FString& OnnxFullPath, FString& OutError)
{
	// 1. Verify contracts.lock.json matches UniteContract_audience_spider8 (R14, R26, R46).
	const TSharedPtr<FJsonObject> LockJson = Race::ReadJson(SpiderFullPath(TEXT("contracts.lock.json")));
	const TArray<TSharedPtr<FJsonValue>>* Creatures = nullptr;
	if (!LockJson || !LockJson->TryGetArrayField(TEXT("creatures"), Creatures))
	{
		OutError = TEXT("cannot read contracts.lock.json");
		return false;
	}
	bool bLocked = false;
	for (const TSharedPtr<FJsonValue>& V : *Creatures)
	{
		const TSharedPtr<FJsonObject> E = V->AsObject();
		if (!E.IsValid() || SpiderJsonStr(*E, TEXT("id")) != UTF8_TO_TCHAR(UniteContract_audience_spider8::kCreature)) continue;
		int32 Version = 0;
		E->TryGetNumberField(TEXT("contract_version"), Version);
		const TSharedPtr<FJsonObject>* H = nullptr;
		if (!E->TryGetObjectField(TEXT("hashes"), H) || !H || !(*H).IsValid()) continue;
		const FString LI = SpiderJsonStr(**H, TEXT("interface_sha256"));
		const FString LM = SpiderJsonStr(**H, TEXT("morphology_sha256"));
		const FString LP = SpiderJsonStr(**H, TEXT("physics_sha256"));
		const FString LMj = SpiderJsonStr(*E, TEXT("mujoco"));
		if (Version == UniteContract_audience_spider8::kContractVersion
			&& LMj == UTF8_TO_TCHAR(UniteContract_audience_spider8::kMujocoVersion)
			&& UniteContract_audience_spider8::VerifySidecarHashes(TCHAR_TO_UTF8(*LI), TCHAR_TO_UTF8(*LM), TCHAR_TO_UTF8(*LP)))
		{
			bLocked = true;
		}
	}
	if (!bLocked)
	{
		OutError = TEXT("contracts.lock.json audience_spider8 entry does not match Unite/audience_spider8.gen.h");
		return false;
	}

	// 2. Verify ONNX bytes, sidecar policy.json, card policy.training.json, and portable:true (R10, R14, R41, R46).
	if (!FPaths::FileExists(OnnxFullPath))
	{
		OutError = FString::Printf(TEXT("missing ONNX at %s"), *OnnxFullPath);
		return false;
	}
	const FString SidecarPath = SpiderSidecarPathFor(OnnxFullPath);
	const TSharedPtr<FJsonObject> Sc = Race::ReadJson(SidecarPath);
	if (!Sc)
	{
		OutError = FString::Printf(TEXT("missing sidecar at %s"), *SidecarPath);
		return false;
	}
	const FString SI = SpiderJsonStr(*Sc, TEXT("interface_sha256"));
	const FString SM = SpiderJsonStr(*Sc, TEXT("morphology_sha256"));
	const FString SP = SpiderJsonStr(*Sc, TEXT("physics_sha256"));
	if (SpiderJsonStr(*Sc, TEXT("creature")) != UTF8_TO_TCHAR(UniteContract_audience_spider8::kCreature)
		|| !UniteContract_audience_spider8::VerifySidecarHashes(TCHAR_TO_UTF8(*SI), TCHAR_TO_UTF8(*SM), TCHAR_TO_UTF8(*SP)))
	{
		OutError = TEXT("sidecar creature or hashes do not match audience_spider8 contract");
		return false;
	}
	int32 ContractVer = 0, NObs = -1, NAct = -1;
	Sc->TryGetNumberField(TEXT("contract_version"), ContractVer);
	Sc->TryGetNumberField(TEXT("n_obs"), NObs);
	Sc->TryGetNumberField(TEXT("n_action"), NAct);
	if (ContractVer != UniteContract_audience_spider8::kContractVersion)
	{
		OutError = FString::Printf(TEXT("contract_version %d != %d"), ContractVer, UniteContract_audience_spider8::kContractVersion);
		return false;
	}
	if (NObs != UniteContract_audience_spider8::kNObs || NAct != UniteContract_audience_spider8::kNAction)
	{
		OutError = FString::Printf(TEXT("shape %d->%d != 115->24"), NObs, NAct);
		return false;
	}
	if (SpiderJsonStr(*Sc, TEXT("mujoco")) != UTF8_TO_TCHAR(UniteContract_audience_spider8::kMujocoVersion))
	{
		OutError = TEXT("sidecar mujoco version mismatch");
		return false;
	}
	bool bPortable = false;
	Sc->TryGetBoolField(TEXT("portable"), bPortable);
	if (!bPortable)
	{
		OutError = TEXT("audience_spider8 brain is not portable (R41)");
		return false;
	}
	if (SpiderJsonStr(*Sc, TEXT("policy_sha256")) != RaceSha256::HexFile(OnnxFullPath))
	{
		OutError = TEXT("policy_sha256 mismatch against ONNX bytes");
		return false;
	}
	const FString CardPath = SpiderCardPathFor(OnnxFullPath);
	const FString CardSha = SpiderJsonStr(*Sc, TEXT("training_card_sha256"));
	if (!CardSha.IsEmpty() && RaceSha256::HexFile(CardPath) != CardSha)
	{
		OutError = TEXT("training_card_sha256 mismatch");
		return false;
	}
	BrainName = FPaths::GetCleanFilename(FPaths::GetPath(OnnxFullPath));
	if (BrainName.IsEmpty()) BrainName = FPaths::GetBaseFilename(OnnxFullPath);

	// 3. Reuse cached ONNX brain across sideline spider spectators to save RAM & load time.
	if (const FRaceBrain* CachedBrain = GSharedSpiderBrains.Find(OnnxFullPath); CachedBrain && CachedBrain->IsValid())
	{
		if (TWeakObjectPtr<UNNEModelData>* CachedData = GSharedSpiderModelData.Find(OnnxFullPath); CachedData && CachedData->IsValid())
		{
			ModelData = CachedData->Get();
		}
		Brain.ShareFrom(*CachedBrain);
		return true;
	}
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *OnnxFullPath))
	{
		OutError = TEXT("failed to read ONNX file");
		return false;
	}
	ModelData = NewObject<UNNEModelData>(GetTransientPackage(), FName(*FString::Printf(TEXT("AudienceSpider8_%s"), *BrainName)));
	ModelData->Init(TEXT("onnx"), Bytes);
	if (!Brain.LoadFromBytes(BrainName, Bytes, ModelData))
	{
		OutError = TEXT("failed to load audience_spider8 model via NNE or FRaceOnnxMlp fallback");
		return false;
	}
	if (Brain.NumIn != UniteContract_audience_spider8::kNObs)
	{
		Brain = FRaceBrain();
		OutError = TEXT("unexpected audience_spider8 input tensor size");
		return false;
	}
	GSharedSpiderModelData.Add(OnnxFullPath, ModelData);
	GSharedSpiderBrains.Add(OnnxFullPath, Brain);
	return true;
}

void ARaceAudienceSpider::BuildVisuals()
{
	UStaticMesh* CylinderMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	UStaticMesh* SphereMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UMaterialInterface* TintMat = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));

	auto MakePart = [&](const FString& CompName, UStaticMesh* Mesh, const FLinearColor& Color) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this, FName(*CompName));
		Comp->SetupAttachment(RootComponent);
		Comp->SetStaticMesh(Mesh);
		Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);	// Chaos stays out: MuJoCo owns all physics
		Comp->SetSimulatePhysics(false);
		Comp->SetCastShadow(true);
		if (TintMat)
		{
			UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(TintMat, this);
			Mid->SetVectorParameterValue(TEXT("Color"), Color);
			Comp->SetMaterial(0, Mid);
		}
		Comp->RegisterComponent();
		return Comp;
	};

	GeomVisuals.Reset();
	for (int32 g = 0; g < Model->ngeom; ++g)
	{
		const int32 BodyId = Model->geom_bodyid[g];
		if (BodyId <= 0 || Model->body_rootid[BodyId] != RootBodyId) continue;
		const int32 Type = Model->geom_type[g];
		if (Type != mjGEOM_CAPSULE && Type != mjGEOM_SPHERE && Type != mjGEOM_ELLIPSOID) continue;

		const float* Rgba = Model->geom_rgba + 4 * g;
		const FLinearColor Col(Rgba[0], Rgba[1], Rgba[2], 1.0f);
		const char* RawName = mj_id2name(Model, mjOBJ_GEOM, g);
		const FString GName = RawName ? UTF8_TO_TCHAR(RawName) : FString::Printf(TEXT("geom_%d"), g);

		FGeomVisual Vis;
		Vis.GeomId = g;
		Vis.GeomType = Type;
		Vis.SizeX = Model->geom_size[3 * g + 0];
		Vis.SizeY = Model->geom_size[3 * g + 1];
		Vis.SizeZ = Model->geom_size[3 * g + 2];

		if (Type == mjGEOM_CAPSULE)
		{
			Vis.BodyComp = MakePart(GName + TEXT("_cyl"), CylinderMesh, Col);
			Vis.CapA = MakePart(GName + TEXT("_capA"), SphereMesh, Col);
			Vis.CapB = MakePart(GName + TEXT("_capB"), SphereMesh, Col);
		}
		else
		{
			Vis.BodyComp = MakePart(GName + TEXT("_mesh"), SphereMesh, Col);
		}
		GeomVisuals.Add(Vis);
	}
	UE_LOG(LogRace, Display, TEXT("[AudienceSpider] created Chaos-free primitive visuals for %d MuJoCo geoms"), GeomVisuals.Num());
}

void ARaceAudienceSpider::StepOnePhysicsTick()
{
	if (!Model || !Data) return;

	if (PhysicsStepCount % UniteContract_audience_spider8::kDecimation == 0)
	{
		if (Brain.IsValid())
		{
			float RolePos[UniteContract_audience_spider8::kNRoles] = {};
			float RoleVel[UniteContract_audience_spider8::kNRoles] = {};
			for (int32 i = 0; i < UniteContract_audience_spider8::kNRoles; ++i)
			{
				RolePos[i] = (float)Data->qpos[RoleQ[i]];
				RoleVel[i] = (float)Data->qvel[RoleV[i]];
			}
			const float Quat[4] = {
				(float)Data->qpos[RootQ + 3],
				(float)Data->qpos[RootQ + 4],
				(float)Data->qpos[RootQ + 5],
				(float)Data->qpos[RootQ + 6]
			};
			const float AngVel[3] = {
				(float)Data->qvel[RootV + 3],
				(float)Data->qvel[RootV + 4],
				(float)Data->qvel[RootV + 5]
			};
			const float Cmd[3] = { 0.0f, 0.0f, 0.0f };

			UniteContract_audience_spider8::BuildObs(RolePos, RoleVel, Quat, AngVel, PrevAction, Cmd, (float)GaitPhase, Obs);

			if (Brain.Run(Obs, Action, UniteContract_audience_spider8::kNAction))
			{
				for (int32 i = 0; i < UniteContract_audience_spider8::kNAction; ++i)
				{
					if (!std::isfinite(Action[i])) Action[i] = 0.0f;
					PrevAction[i] = Action[i];
				}
				UniteContract_audience_spider8::MapAction(Action, Targets);
			}
			GaitPhase = std::fmod(GaitPhase + (double)UniteContract_audience_spider8::kControlDt / kSpiderGaitPeriodS, 1.0);
		}
		else
		{
			for (int32 i = 0; i < UniteContract_audience_spider8::kNRoles; ++i)
			{
				Targets[i] = UniteContract_audience_spider8::kRoleDefaults[i];
			}
		}
	}

	for (int32 i = 0; i < UniteContract_audience_spider8::kNRoles; ++i)
	{
		Data->ctrl[RoleCtrl[i]] = (double)Targets[i];
	}
	mj_step(Model, Data);
	++PhysicsStepCount;
}

void ARaceAudienceSpider::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bReady || !Model || !Data) return;

	AccumulatorS += FMath::Clamp((double)DeltaSeconds, 0.0, 0.05);
	const double Dt = (double)UniteContract_audience_spider8::kTimestep;
	int32 Steps = 0;
	while (AccumulatorS >= Dt && Steps < 20)
	{
		StepOnePhysicsTick();
		AccumulatorS -= Dt;
		++Steps;
	}
	if (Steps > 0)
	{
		mj_forward(Model, Data);
		SyncVisuals();
	}
}

void ARaceAudienceSpider::SyncVisuals()
{
	if (!Model || !Data) return;
	for (const FGeomVisual& Vis : GeomVisuals)
	{
		const double* PosMj = Data->geom_xpos + 3 * Vis.GeomId;
		const double* MatMj = Data->geom_xmat + 9 * Vis.GeomId;
		double QuatMj[4] = { 1.0, 0.0, 0.0, 0.0 };
		mju_mat2Quat(QuatMj, MatMj);

		const FVector CenterUE = MjUtils::MjToUEPosition(PosMj);
		const FQuat RotUE = MjUtils::MjToUERotation(QuatMj);

		if (Vis.GeomType == mjGEOM_CAPSULE)
		{
			const double RadiusCm = Vis.SizeX * 100.0;
			const double HalfLenCm = Vis.SizeY * 100.0;
			const double RScale = RadiusCm / 50.0;
			if (Vis.BodyComp)
			{
				Vis.BodyComp->SetWorldLocationAndRotation(CenterUE, RotUE);
				Vis.BodyComp->SetWorldScale3D(FVector(RScale, RScale, HalfLenCm / 50.0));
			}
			const FVector AxisUE = RotUE.GetAxisZ();
			if (Vis.CapA)
			{
				Vis.CapA->SetWorldLocationAndRotation(CenterUE + AxisUE * HalfLenCm, RotUE);
				Vis.CapA->SetWorldScale3D(FVector(RScale));
			}
			if (Vis.CapB)
			{
				Vis.CapB->SetWorldLocationAndRotation(CenterUE - AxisUE * HalfLenCm, RotUE);
				Vis.CapB->SetWorldScale3D(FVector(RScale));
			}
		}
		else if (Vis.GeomType == mjGEOM_ELLIPSOID)
		{
			if (Vis.BodyComp)
			{
				Vis.BodyComp->SetWorldLocationAndRotation(CenterUE, RotUE);
				Vis.BodyComp->SetWorldScale3D(FVector(Vis.SizeX * 2.0, Vis.SizeY * 2.0, Vis.SizeZ * 2.0));
			}
		}
		else
		{
			const double RScale = (Vis.SizeX * 100.0) / 50.0;
			if (Vis.BodyComp)
			{
				Vis.BodyComp->SetWorldLocationAndRotation(CenterUE, RotUE);
				Vis.BodyComp->SetWorldScale3D(FVector(RScale));
			}
		}
	}
}
