#include "RaceOnnxMlp.h"

#include "Misc/ScopeLock.h"
#include <cmath>
#include <cstring>

#if defined(_M_X64) || defined(__x86_64__)
#include <immintrin.h>
#define PORACE_HAS_SSE2 1
#elif defined(__ARM_NEON) || defined(_M_ARM64)
#include <arm_neon.h>
#define PORACE_HAS_NEON 1
#endif

namespace
{
	inline float DotProductSimd(const float* A, const float* B, int32 K)
	{
		int32 i = 0;
#if defined(PORACE_HAS_SSE2)
		__m128 Acc = _mm_setzero_ps();
		for (; i + 4 <= K; i += 4)
		{
			Acc = _mm_add_ps(Acc, _mm_mul_ps(_mm_loadu_ps(A + i), _mm_loadu_ps(B + i)));
		}
		__m128 Shuf = _mm_movehl_ps(Acc, Acc);
		__m128 Sums = _mm_add_ps(Acc, Shuf);
		Shuf = _mm_shuffle_ps(Sums, Sums, 1);
		float Sum = _mm_cvtss_f32(_mm_add_ss(Sums, Shuf));
#elif defined(PORACE_HAS_NEON)
		float32x4_t Acc = vdupq_n_f32(0.f);
		for (; i + 4 <= K; i += 4)
		{
			Acc = vmlaq_f32(Acc, vld1q_f32(A + i), vld1q_f32(B + i));
		}
		float Sum = vaddvq_f32(Acc);
#else
		float Sum = 0.f;
#endif
		for (; i < K; ++i) Sum += A[i] * B[i];
		return Sum;
	}

	inline float GeluApprox(float X)
	{
		constexpr float kInvSqrt2 = 0.70710678118654752440f;
		return 0.5f * X * (1.f + std::erf(X * kInvSqrt2));
	}

	struct FProtoReader
	{
		const uint8* Data = nullptr;
		int64 Size = 0;
		int64 Pos = 0;

		FProtoReader(const uint8* InData, int64 InSize) : Data(InData), Size(InSize) {}

		bool Eof() const { return Pos >= Size; }

		bool ReadVarint(uint64& OutVal)
		{
			OutVal = 0;
			int32 Shift = 0;
			while (Pos < Size && Shift < 70)
			{
				const uint8 B = Data[Pos++];
				OutVal |= static_cast<uint64>(B & 0x7Fu) << Shift;
				if ((B & 0x80u) == 0) return true;
				Shift += 7;
			}
			return false;
		}

		bool ReadTag(uint32& OutField, uint32& OutWire)
		{
			uint64 Tag = 0;
			if (!ReadVarint(Tag)) return false;
			OutField = static_cast<uint32>(Tag >> 3);
			OutWire = static_cast<uint32>(Tag & 0x7u);
			return true;
		}

		bool ReadFixed32(uint32& OutVal)
		{
			if (Pos + 4 > Size) return false;
			std::memcpy(&OutVal, Data + Pos, 4);
			Pos += 4;
			return true;
		}

		bool ReadFloat(float& OutVal)
		{
			uint32 Bits = 0;
			if (!ReadFixed32(Bits)) return false;
			std::memcpy(&OutVal, &Bits, 4);
			return true;
		}

		bool ReadBytes(const uint8*& OutPtr, int64& OutLen)
		{
			uint64 Len = 0;
			if (!ReadVarint(Len)) return false;
			if (Len > static_cast<uint64>(Size - Pos)) return false;
			OutPtr = Data + Pos;
			OutLen = static_cast<int64>(Len);
			Pos += OutLen;
			return true;
		}

		bool ReadString(FString& OutStr)
		{
			const uint8* Ptr = nullptr;
			int64 Len = 0;
			if (!ReadBytes(Ptr, Len)) return false;
			if (Len == 0) { OutStr.Empty(); return true; }
			FUTF8ToTCHAR Conv(reinterpret_cast<const ANSICHAR*>(Ptr), static_cast<int32>(Len));
			OutStr = FString(Conv.Length(), Conv.Get());
			return true;
		}

		bool SkipField(uint32 WireType)
		{
			uint64 Dummy = 0;
			const uint8* Ptr = nullptr;
			int64 Len = 0;
			switch (WireType)
			{
			case 0: return ReadVarint(Dummy);
			case 1: if (Pos + 8 > Size) return false; Pos += 8; return true;
			case 2: return ReadBytes(Ptr, Len);
			case 5: if (Pos + 4 > Size) return false; Pos += 4; return true;
			default: return false;
			}
		}
	};

	bool ParseShapeDims(const uint8* Data, int64 Size, TArray<int64>& OutDims)
	{
		FProtoReader R(Data, Size);
		while (!R.Eof())
		{
			uint32 Field = 0, Wire = 0;
			if (!R.ReadTag(Field, Wire)) return false;
			if (Field == 1 && Wire == 2)
			{
				const uint8* DimPtr = nullptr;
				int64 DimLen = 0;
				if (!R.ReadBytes(DimPtr, DimLen)) return false;
				FProtoReader DR(DimPtr, DimLen);
				int64 Val = -1;
				while (!DR.Eof())
				{
					uint32 DF = 0, DW = 0;
					if (!DR.ReadTag(DF, DW)) return false;
					if (DF == 1 && DW == 0)
					{
						uint64 V = 0;
						if (!DR.ReadVarint(V)) return false;
						Val = static_cast<int64>(V);
					}
					else if (!DR.SkipField(DW)) return false;
				}
				OutDims.Add(Val);
			}
			else if (!R.SkipField(Wire)) return false;
		}
		return true;
	}

	bool ParseValueInfo(const uint8* Data, int64 Size, FString& OutName, TArray<int64>& OutDims)
	{
		FProtoReader R(Data, Size);
		while (!R.Eof())
		{
			uint32 Field = 0, Wire = 0;
			if (!R.ReadTag(Field, Wire)) return false;
			if (Field == 1 && Wire == 2) { if (!R.ReadString(OutName)) return false; }
			else if (Field == 2 && Wire == 2)
			{
				const uint8* TPtr = nullptr;
				int64 TLen = 0;
				if (!R.ReadBytes(TPtr, TLen)) return false;
				FProtoReader TR(TPtr, TLen);
				while (!TR.Eof())
				{
					uint32 TF = 0, TW = 0;
					if (!TR.ReadTag(TF, TW)) return false;
					if (TF == 1 && TW == 2)
					{
						const uint8* TTPtr = nullptr;
						int64 TTLen = 0;
						if (!TR.ReadBytes(TTPtr, TTLen)) return false;
						FProtoReader TTR(TTPtr, TTLen);
						while (!TTR.Eof())
						{
							uint32 TTF = 0, TTW = 0;
							if (!TTR.ReadTag(TTF, TTW)) return false;
							if (TTF == 2 && TTW == 2)
							{
								const uint8* SPtr = nullptr;
								int64 SLen = 0;
								if (!TTR.ReadBytes(SPtr, SLen)) return false;
								if (!ParseShapeDims(SPtr, SLen, OutDims)) return false;
							}
							else if (!TTR.SkipField(TTW)) return false;
						}
					}
					else if (!TR.SkipField(TW)) return false;
				}
			}
			else if (!R.SkipField(Wire)) return false;
		}
		return true;
	}

	bool ParseTensorProto(const uint8* Data, int64 Size, FString& OutName, TArray<int64>& OutDims, TArray<float>& OutValues, FString* OutError)
	{
		FProtoReader R(Data, Size);
		int32 DataType = 0;
		const uint8* RawPtr = nullptr;
		int64 RawLen = 0;
		TArray<float> FloatData;

		while (!R.Eof())
		{
			uint32 Field = 0, Wire = 0;
			if (!R.ReadTag(Field, Wire)) return false;
			if (Field == 1 && Wire == 0)
			{
				uint64 V = 0;
				if (!R.ReadVarint(V)) return false;
				OutDims.Add(static_cast<int64>(V));
			}
			else if (Field == 1 && Wire == 2)
			{
				const uint8* P = nullptr;
				int64 L = 0;
				if (!R.ReadBytes(P, L)) return false;
				FProtoReader PR(P, L);
				while (!PR.Eof())
				{
					uint64 V = 0;
					if (!PR.ReadVarint(V)) return false;
					OutDims.Add(static_cast<int64>(V));
				}
			}
			else if (Field == 2 && Wire == 0)
			{
				uint64 V = 0;
				if (!R.ReadVarint(V)) return false;
				DataType = static_cast<int32>(V);
			}
			else if (Field == 4 && Wire == 5)
			{
				float F = 0.f;
				if (!R.ReadFloat(F)) return false;
				FloatData.Add(F);
			}
			else if (Field == 4 && Wire == 2)
			{
				const uint8* P = nullptr;
				int64 L = 0;
				if (!R.ReadBytes(P, L)) return false;
				if (L % 4 != 0) return false;
				const int32 Count = static_cast<int32>(L / 4);
				const int32 Base = FloatData.Num();
				FloatData.SetNumUninitialized(Base + Count);
				std::memcpy(FloatData.GetData() + Base, P, static_cast<size_t>(L));
			}
			else if (Field == 8 && Wire == 2)
			{
				if (!R.ReadString(OutName)) return false;
			}
			else if (Field == 9 && Wire == 2)
			{
				if (!R.ReadBytes(RawPtr, RawLen)) return false;
			}
			else if (!R.SkipField(Wire)) return false;
		}

		if (DataType != 1)
		{
			if (OutError) *OutError = FString::Printf(TEXT("initializer %s has unsupported data_type %d (expected float32)"), *OutName, DataType);
			return false;
		}

		if (RawPtr && RawLen > 0)
		{
			if (RawLen % 4 != 0) return false;
			const int32 Count = static_cast<int32>(RawLen / 4);
			OutValues.SetNumUninitialized(Count);
			std::memcpy(OutValues.GetData(), RawPtr, static_cast<size_t>(RawLen));
		}
		else
		{
			OutValues = MoveTemp(FloatData);
		}
		return true;
	}

	struct FRawNode
	{
		FString OpType;
		TArray<FString> Inputs;
		TArray<FString> Outputs;
		float Alpha = 1.f;
		float Beta = 1.f;
		float Epsilon = 1e-5f;
		bool bTransA = false;
		bool bTransB = false;
		float ClipMin = -FLT_MAX;
		float ClipMax = FLT_MAX;
		bool bHasAlpha = false;
	};

	bool ParseNodeProto(const uint8* Data, int64 Size, FRawNode& OutNode)
	{
		FProtoReader R(Data, Size);
		while (!R.Eof())
		{
			uint32 Field = 0, Wire = 0;
			if (!R.ReadTag(Field, Wire)) return false;
			if (Field == 1 && Wire == 2) { FString S; if (!R.ReadString(S)) return false; OutNode.Inputs.Add(MoveTemp(S)); }
			else if (Field == 2 && Wire == 2) { FString S; if (!R.ReadString(S)) return false; OutNode.Outputs.Add(MoveTemp(S)); }
			else if (Field == 4 && Wire == 2) { if (!R.ReadString(OutNode.OpType)) return false; }
			else if (Field == 5 && Wire == 2)
			{
				const uint8* APtr = nullptr;
				int64 ALen = 0;
				if (!R.ReadBytes(APtr, ALen)) return false;
				FProtoReader AR(APtr, ALen);
				FString AName;
				float AF = 0.f;
				int64 AI = 0;
				while (!AR.Eof())
				{
					uint32 AFd = 0, AW = 0;
					if (!AR.ReadTag(AFd, AW)) return false;
					if (AFd == 1 && AW == 2) { if (!AR.ReadString(AName)) return false; }
					else if (AFd == 2 && AW == 5) { if (!AR.ReadFloat(AF)) return false; }
					else if (AFd == 3 && AW == 0) { uint64 V = 0; if (!AR.ReadVarint(V)) return false; AI = static_cast<int64>(V); }
					else if (!AR.SkipField(AW)) return false;
				}
				if (AName == TEXT("alpha")) { OutNode.Alpha = AF; OutNode.bHasAlpha = true; }
				else if (AName == TEXT("beta")) { OutNode.Beta = AF; }
				else if (AName == TEXT("epsilon")) { OutNode.Epsilon = AF; }
				else if (AName == TEXT("transA")) { OutNode.bTransA = (AI != 0); }
				else if (AName == TEXT("transB")) { OutNode.bTransB = (AI != 0); }
				else if (AName == TEXT("min")) { OutNode.ClipMin = AF; }
				else if (AName == TEXT("max")) { OutNode.ClipMax = AF; }
			}
			else if (!R.SkipField(Wire)) return false;
		}
		return true;
	}
}

bool FRaceOnnxMlp::Load(TArrayView<const uint8> OnnxBytes, FString* OutError)
{
	bValid = false;
	NumIn = NumOut = 0;
	InputSlot = OutputSlot = -1;
	SlotData.Reset();
	SlotIsConst.Reset();
	SlotSize.Reset();
	Nodes.Reset();
	SlotBuffers.Reset();
	MaxBatchCap = 1;

	if (OnnxBytes.Num() <= 0)
	{
		if (OutError) *OutError = TEXT("empty ONNX buffer");
		return false;
	}

	const uint8* GraphPtr = nullptr;
	int64 GraphLen = 0;
	{
		FProtoReader MR(OnnxBytes.GetData(), OnnxBytes.Num());
		while (!MR.Eof())
		{
			uint32 Field = 0, Wire = 0;
			if (!MR.ReadTag(Field, Wire)) { if (OutError) *OutError = TEXT("truncated ModelProto"); return false; }
			if (Field == 7 && Wire == 2)
			{
				if (!MR.ReadBytes(GraphPtr, GraphLen)) { if (OutError) *OutError = TEXT("truncated GraphProto"); return false; }
			}
			else if (!MR.SkipField(Wire)) { if (OutError) *OutError = TEXT("invalid wire type in ModelProto"); return false; }
		}
	}
	if (!GraphPtr || GraphLen <= 0)
	{
		if (OutError) *OutError = TEXT("ModelProto missing graph");
		return false;
	}

	TMap<FString, int32> NameToSlot;
	auto GetOrAddSlot = [&](const FString& Name) -> int32
	{
		if (const int32* Found = NameToSlot.Find(Name)) return *Found;
		const int32 Idx = SlotData.AddDefaulted();
		SlotIsConst.Add(false);
		SlotSize.Add(0);
		NameToSlot.Add(Name, Idx);
		return Idx;
	};

	TArray<FRawNode> RawNodes;
	FString InName, OutName;
	TArray<int64> InDims, OutDims;

	{
		FProtoReader GR(GraphPtr, GraphLen);
		while (!GR.Eof())
		{
			uint32 Field = 0, Wire = 0;
			if (!GR.ReadTag(Field, Wire)) { if (OutError) *OutError = TEXT("truncated GraphProto tag"); return false; }
			if (Field == 1 && Wire == 2)
			{
				const uint8* NPtr = nullptr;
				int64 NLen = 0;
				if (!GR.ReadBytes(NPtr, NLen)) return false;
				FRawNode RN;
				if (!ParseNodeProto(NPtr, NLen, RN)) { if (OutError) *OutError = TEXT("invalid NodeProto"); return false; }
				RawNodes.Add(MoveTemp(RN));
			}
			else if (Field == 5 && Wire == 2)
			{
				const uint8* IPtr = nullptr;
				int64 ILen = 0;
				if (!GR.ReadBytes(IPtr, ILen)) return false;
				FString TName;
				TArray<int64> TDims;
				TArray<float> TVals;
				if (!ParseTensorProto(IPtr, ILen, TName, TDims, TVals, OutError)) return false;
				const int32 Slot = GetOrAddSlot(TName);
				SlotData[Slot].Dims = MoveTemp(TDims);
				SlotSize[Slot] = TVals.Num();
				SlotData[Slot].Values = MoveTemp(TVals);
				SlotIsConst[Slot] = true;
			}
			else if (Field == 11 && Wire == 2)
			{
				const uint8* VPtr = nullptr;
				int64 VLen = 0;
				if (!GR.ReadBytes(VPtr, VLen)) return false;
				FString VN;
				TArray<int64> VD;
				if (!ParseValueInfo(VPtr, VLen, VN, VD)) return false;
				if (InName.IsEmpty() && !NameToSlot.Contains(VN))
				{
					InName = VN;
					InDims = MoveTemp(VD);
				}
			}
			else if (Field == 12 && Wire == 2)
			{
				const uint8* VPtr = nullptr;
				int64 VLen = 0;
				if (!GR.ReadBytes(VPtr, VLen)) return false;
				FString VN;
				TArray<int64> VD;
				if (!ParseValueInfo(VPtr, VLen, VN, VD)) return false;
				if (OutName.IsEmpty())
				{
					OutName = VN;
					OutDims = MoveTemp(VD);
				}
			}
			else if (!GR.SkipField(Wire)) return false;
		}
	}

	if (InName.IsEmpty() || OutName.IsEmpty() || RawNodes.Num() == 0)
	{
		if (OutError) *OutError = TEXT("graph missing input, output, or nodes");
		return false;
	}
	if (InDims.Num() >= 2 && InDims[1] > 0) NumIn = static_cast<int32>(InDims[1]);
	else if (InDims.Num() == 1 && InDims[0] > 0) NumIn = static_cast<int32>(InDims[0]);
	if (OutDims.Num() >= 2 && OutDims[1] > 0) NumOut = static_cast<int32>(OutDims[1]);
	else if (OutDims.Num() == 1 && OutDims[0] > 0) NumOut = static_cast<int32>(OutDims[0]);
	if (NumIn <= 0 || NumOut <= 0)
	{
		if (OutError) *OutError = FString::Printf(TEXT("invalid IO dimensions %d->%d"), NumIn, NumOut);
		return false;
	}

	InputSlot = GetOrAddSlot(InName);
	SlotSize[InputSlot] = NumIn;
	OutputSlot = GetOrAddSlot(OutName);

	// Track which constant weight slots are already transposed (in case shared).
	TSet<int32> TransposedSlots;

	Nodes.Reserve(RawNodes.Num());
	for (const FRawNode& RN : RawNodes)
	{
		FNode N;
		if (RN.OpType == TEXT("Gemm")) N.Op = EOp::Gemm;
		else if (RN.OpType == TEXT("MatMul")) N.Op = EOp::MatMul;
		else if (RN.OpType == TEXT("Add")) N.Op = EOp::Add;
		else if (RN.OpType == TEXT("Sub")) N.Op = EOp::Sub;
		else if (RN.OpType == TEXT("Mul")) N.Op = EOp::Mul;
		else if (RN.OpType == TEXT("Div")) N.Op = EOp::Div;
		else if (RN.OpType == TEXT("Min")) N.Op = EOp::Min;
		else if (RN.OpType == TEXT("Max")) N.Op = EOp::Max;
		else if (RN.OpType == TEXT("Elu")) N.Op = EOp::Elu;
		else if (RN.OpType == TEXT("Relu")) N.Op = EOp::Relu;
		else if (RN.OpType == TEXT("Tanh")) N.Op = EOp::Tanh;
		else if (RN.OpType == TEXT("Sigmoid")) N.Op = EOp::Sigmoid;
		else if (RN.OpType == TEXT("Clip")) N.Op = EOp::Clip;
		else if (RN.OpType == TEXT("Silu")) N.Op = EOp::Silu;
		else if (RN.OpType == TEXT("Gelu")) N.Op = EOp::Gelu;
		else if (RN.OpType == TEXT("LayerNormalization")) N.Op = EOp::LayerNormalization;
		else
		{
			if (OutError) *OutError = FString::Printf(TEXT("unsupported ONNX op '%s'"), *RN.OpType);
			return false;
		}

		if (RN.Outputs.Num() < 1)
		{
			if (OutError) *OutError = FString::Printf(TEXT("op %s has no output"), *RN.OpType);
			return false;
		}
		N.NumInputs = FMath::Min(RN.Inputs.Num(), 3);
		for (int32 i = 0; i < N.NumInputs; ++i)
		{
			if (N.Op == EOp::Clip && i > 0 && RN.Inputs[i].IsEmpty())
			{
				N.InputIdx[i] = -1;
				continue;
			}
			if (!NameToSlot.Contains(RN.Inputs[i]))
			{
				if (OutError) *OutError = FString::Printf(TEXT("op %s references unknown input '%s'"), *RN.OpType, *RN.Inputs[i]);
				return false;
			}
			N.InputIdx[i] = NameToSlot[RN.Inputs[i]];
		}
		N.OutputIdx = GetOrAddSlot(RN.Outputs[0]);
		N.Alpha = RN.bHasAlpha ? RN.Alpha : 1.f;
		N.Beta = RN.Beta;
		N.Epsilon = RN.Epsilon;
		N.bTransA = RN.bTransA;
		N.bTransB = RN.bTransB;
		N.ClipMin = RN.ClipMin;
		N.ClipMax = RN.ClipMax;

		int32 OutElems = 0;
		if (N.Op == EOp::Gemm || N.Op == EOp::MatMul)
		{
			if (N.NumInputs < 2 || !SlotIsConst[N.InputIdx[1]] || SlotData[N.InputIdx[1]].Dims.Num() != 2)
			{
				if (OutError) *OutError = FString::Printf(TEXT("op %s expects constant 2D weight tensor B"), *RN.OpType);
				return false;
			}
			FTensorData& Weight = SlotData[N.InputIdx[1]];
			const int32 InLen = SlotSize[N.InputIdx[0]];
			const int64 R = Weight.Dims[0];
			const int64 C = Weight.Dims[1];
			const int32 K = static_cast<int32>(N.bTransB ? C : R);
			const int32 OutN = static_cast<int32>(N.bTransB ? R : C);
			if (InLen != K || OutN <= 0)
			{
				if (OutError) *OutError = FString::Printf(TEXT("op %s shape mismatch: in=%d, B=[%lld,%lld], transB=%d"), *RN.OpType, InLen, R, C, N.bTransB ? 1 : 0);
				return false;
			}
			// Pre-transpose [K, OutN] -> row-major [OutN, K] once at load time for contiguous SIMD dot products.
			if (!N.bTransB && !TransposedSlots.Contains(N.InputIdx[1]))
			{
				TArray<float> Transposed;
				Transposed.SetNumUninitialized(K * OutN);
				for (int32 r = 0; r < K; ++r)
				{
					for (int32 c = 0; c < OutN; ++c)
					{
						Transposed[static_cast<int64>(c) * K + r] = Weight.Values[static_cast<int64>(r) * OutN + c];
					}
				}
				Weight.Values = MoveTemp(Transposed);
				Weight.Dims[0] = OutN;
				Weight.Dims[1] = K;
				TransposedSlots.Add(N.InputIdx[1]);
			}
			N.bTransB = true;
			OutElems = OutN;
		}
		else if (N.NumInputs >= 1)
		{
			OutElems = SlotSize[N.InputIdx[0]];
		}
		if (OutElems <= 0)
		{
			if (OutError) *OutError = FString::Printf(TEXT("op %s produced invalid output size %d"), *RN.OpType, OutElems);
			return false;
		}
		SlotSize[N.OutputIdx] = OutElems;
		Nodes.Add(N);
	}

	if (SlotSize[OutputSlot] != NumOut)
	{
		if (OutError) *OutError = FString::Printf(TEXT("output slot size %d != declared %d"), SlotSize[OutputSlot], NumOut);
		return false;
	}

	// Preallocate activation buffers for up to 8 concurrent racers (zero allocations in Run / RunBatch).
	MaxBatchCap = 8;
	SlotBuffers.SetNum(SlotData.Num());
	for (int32 i = 0; i < SlotData.Num(); ++i)
	{
		if (!SlotIsConst[i] && SlotSize[i] > 0)
		{
			SlotBuffers[i].SetNumZeroed(SlotSize[i] * MaxBatchCap);
		}
	}

	bValid = true;
	return true;
}

bool FRaceOnnxMlp::Run(const float* InObs, float* OutAction, int32 NumAction) const
{
	return RunBatch(InObs, OutAction, 1, NumAction);
}

bool FRaceOnnxMlp::RunBatch(const float* InObsBatch, float* OutActionBatch, int32 BatchSize, int32 NumAction) const
{
	if (!bValid || !InObsBatch || !OutActionBatch || BatchSize <= 0 || NumAction != NumOut) return false;

	FScopeLock Lock(&ExecLock);
	if (BatchSize > MaxBatchCap)
	{
		MaxBatchCap = BatchSize;
		for (int32 i = 0; i < SlotData.Num(); ++i)
		{
			if (!SlotIsConst[i] && SlotSize[i] > 0)
			{
				SlotBuffers[i].SetNumZeroed(SlotSize[i] * MaxBatchCap);
			}
		}
	}

	auto ReadPtr = [&](int32 Slot) -> const float*
	{
		return SlotIsConst[Slot] ? SlotData[Slot].Values.GetData() : SlotBuffers[Slot].GetData();
	};

	std::memcpy(SlotBuffers[InputSlot].GetData(), InObsBatch, static_cast<size_t>(BatchSize) * NumIn * sizeof(float));

	for (const FNode& N : Nodes)
	{
		float* YBase = SlotBuffers[N.OutputIdx].GetData();
		const int32 OutLen = SlotSize[N.OutputIdx];

		switch (N.Op)
		{
		case EOp::Gemm:
		case EOp::MatMul:
		{
			const float* ABase = ReadPtr(N.InputIdx[0]);
			const float* B = ReadPtr(N.InputIdx[1]);
			const int32 K = SlotSize[N.InputIdx[0]];
			const float* C = (N.Op == EOp::Gemm && N.NumInputs >= 3) ? ReadPtr(N.InputIdx[2]) : nullptr;
			const int32 CLen = (N.Op == EOp::Gemm && N.NumInputs >= 3) ? SlotSize[N.InputIdx[2]] : 0;
			const float Alpha = (N.Op == EOp::Gemm) ? N.Alpha : 1.f;
			const float Beta = (N.Op == EOp::Gemm) ? N.Beta : 0.f;

			for (int32 b = 0; b < BatchSize; ++b)
			{
				const float* A = ABase + static_cast<int64>(b) * K;
				float* Y = YBase + static_cast<int64>(b) * OutLen;
				for (int32 j = 0; j < OutLen; ++j)
				{
					const float* Brow = B + static_cast<int64>(j) * K;
					float Val = Alpha * DotProductSimd(A, Brow, K);
					if (C) Val += Beta * C[CLen == 1 ? 0 : j];
					Y[j] = Val;
				}
			}
			break;
		}
		case EOp::Elu:
		{
			const float* X = ReadPtr(N.InputIdx[0]);
			const float A = N.Alpha;
			const int32 Total = OutLen * BatchSize;
			for (int32 i = 0; i < Total; ++i) YBase[i] = X[i] > 0.f ? X[i] : A * std::expm1(X[i]);
			break;
		}
		case EOp::Relu:
		{
			const float* X = ReadPtr(N.InputIdx[0]);
			const int32 Total = OutLen * BatchSize;
			for (int32 i = 0; i < Total; ++i) YBase[i] = X[i] > 0.f ? X[i] : 0.f;
			break;
		}
		case EOp::Tanh:
		{
			const float* X = ReadPtr(N.InputIdx[0]);
			const int32 Total = OutLen * BatchSize;
			for (int32 i = 0; i < Total; ++i) YBase[i] = std::tanh(X[i]);
			break;
		}
		case EOp::Sigmoid:
		{
			const float* X = ReadPtr(N.InputIdx[0]);
			const int32 Total = OutLen * BatchSize;
			for (int32 i = 0; i < Total; ++i) YBase[i] = 1.f / (1.f + std::exp(-X[i]));
			break;
		}
		case EOp::Silu:
		{
			const float* X = ReadPtr(N.InputIdx[0]);
			const int32 Total = OutLen * BatchSize;
			for (int32 i = 0; i < Total; ++i) YBase[i] = X[i] / (1.f + std::exp(-X[i]));
			break;
		}
		case EOp::Gelu:
		{
			const float* X = ReadPtr(N.InputIdx[0]);
			const int32 Total = OutLen * BatchSize;
			for (int32 i = 0; i < Total; ++i) YBase[i] = GeluApprox(X[i]);
			break;
		}
		case EOp::Clip:
		{
			const float* XBase = ReadPtr(N.InputIdx[0]);
			const float* MinPtr = (N.NumInputs >= 2 && N.InputIdx[1] >= 0 && SlotIsConst[N.InputIdx[1]]) ? ReadPtr(N.InputIdx[1]) : nullptr;
			const int32 MinLen = MinPtr ? SlotSize[N.InputIdx[1]] : 0;
			const float* MaxPtr = (N.NumInputs >= 3 && N.InputIdx[2] >= 0 && SlotIsConst[N.InputIdx[2]]) ? ReadPtr(N.InputIdx[2]) : nullptr;
			const int32 MaxLen = MaxPtr ? SlotSize[N.InputIdx[2]] : 0;
			for (int32 b = 0; b < BatchSize; ++b)
			{
				const float* X = XBase + static_cast<int64>(b) * OutLen;
				float* Y = YBase + static_cast<int64>(b) * OutLen;
				for (int32 i = 0; i < OutLen; ++i)
				{
					const float Lo = (MinPtr && MinLen > 0) ? MinPtr[MinLen == 1 ? 0 : i] : N.ClipMin;
					const float Hi = (MaxPtr && MaxLen > 0) ? MaxPtr[MaxLen == 1 ? 0 : i] : N.ClipMax;
					Y[i] = FMath::Clamp(X[i], Lo, Hi);
				}
			}
			break;
		}
		case EOp::LayerNormalization:
		{
			const float* XBase = ReadPtr(N.InputIdx[0]);
			const float* Scale = (N.NumInputs >= 2) ? ReadPtr(N.InputIdx[1]) : nullptr;
			const float* Bias = (N.NumInputs >= 3) ? ReadPtr(N.InputIdx[2]) : nullptr;
			for (int32 b = 0; b < BatchSize; ++b)
			{
				const float* X = XBase + static_cast<int64>(b) * OutLen;
				float* Y = YBase + static_cast<int64>(b) * OutLen;
				float Mean = 0.f;
				for (int32 i = 0; i < OutLen; ++i) Mean += X[i];
				Mean /= static_cast<float>(OutLen);
				float Var = 0.f;
				for (int32 i = 0; i < OutLen; ++i) { const float D = X[i] - Mean; Var += D * D; }
				const float InvStd = 1.f / std::sqrt(Var / static_cast<float>(OutLen) + N.Epsilon);
				for (int32 i = 0; i < OutLen; ++i)
				{
					float V = (X[i] - Mean) * InvStd;
					if (Scale) V *= Scale[i];
					if (Bias) V += Bias[i];
					Y[i] = V;
				}
			}
			break;
		}
		case EOp::Add:
		case EOp::Sub:
		case EOp::Mul:
		case EOp::Div:
		case EOp::Min:
		case EOp::Max:
		{
			const float* ABase = ReadPtr(N.InputIdx[0]);
			const float* BBase = ReadPtr(N.InputIdx[1]);
			const bool bBConst = SlotIsConst[N.InputIdx[1]];
			const int32 BLen = SlotSize[N.InputIdx[1]];
			for (int32 b = 0; b < BatchSize; ++b)
			{
				const float* A = ABase + static_cast<int64>(b) * OutLen;
				const float* B = bBConst ? BBase : (BBase + static_cast<int64>(b) * BLen);
				float* Y = YBase + static_cast<int64>(b) * OutLen;
				for (int32 i = 0; i < OutLen; ++i)
				{
					const float bv = B[BLen == 1 ? 0 : i];
					if (N.Op == EOp::Add) Y[i] = A[i] + bv;
					else if (N.Op == EOp::Sub) Y[i] = A[i] - bv;
					else if (N.Op == EOp::Mul) Y[i] = A[i] * bv;
					else if (N.Op == EOp::Div) Y[i] = A[i] / bv;
					else if (N.Op == EOp::Min) Y[i] = FMath::Min(A[i], bv);
					else Y[i] = FMath::Max(A[i], bv);
				}
			}
			break;
		}
		}
	}

	std::memcpy(OutActionBatch, SlotBuffers[OutputSlot].GetData(), static_cast<size_t>(BatchSize) * NumOut * sizeof(float));
	return true;
}
