#pragma once

// Minimal, zero-dependency, deterministic float32 ONNX-protobuf MLP evaluator.
// Used as the fallback runtime on platforms where NNERuntimeORTCpu is unavailable (Android),
// and for shared batched SIMD inference across identical UNITE brains.
// Supports: Gemm, MatMul, Add, Sub, Mul, Div, Elu, Relu, Tanh, Sigmoid, Clip, Silu, Gelu, LayerNormalization.
// Pre-transposes weight matrices into row-major [OutN, K] layout on Load() and preallocates activation
// buffers so Run() and RunBatch() perform zero heap allocations in the hot loop.

#include "CoreMinimal.h"

class PORACEUNREAL_API FRaceOnnxMlp
{
public:
	bool Load(TArrayView<const uint8> OnnxBytes, FString* OutError = nullptr);
	bool IsValid() const { return bValid; }
	int32 GetInputSize() const { return NumIn; }
	int32 GetOutputSize() const { return NumOut; }
	bool Run(const float* InObs, float* OutAction, int32 NumAction) const;
	/** Batched evaluation for B rows sharing identical weights (stride NumIn -> NumAction). */
	bool RunBatch(const float* InObsBatch, float* OutActionBatch, int32 BatchSize, int32 NumAction) const;

private:
	enum class EOp : uint8
	{
		Gemm,
		MatMul,
		Add,
		Sub,
		Mul,
		Div,
		Min,
		Max,
		Elu,
		Relu,
		Tanh,
		Sigmoid,
		Clip,
		Silu,
		Gelu,
		LayerNormalization,
	};

	struct FTensorData
	{
		TArray<int64> Dims;
		TArray<float> Values;
	};

	struct FNode
	{
		EOp Op = EOp::Gemm;
		int32 InputIdx[3] = { -1, -1, -1 };
		int32 NumInputs = 0;
		int32 OutputIdx = -1;
		float Alpha = 1.f;
		float Beta = 1.f;
		float Epsilon = 1e-5f;
		bool bTransA = false;
		bool bTransB = false;
		float ClipMin = -FLT_MAX;
		float ClipMax = FLT_MAX;
	};

	bool bValid = false;
	int32 NumIn = 0;
	int32 NumOut = 0;
	int32 InputSlot = -1;
	int32 OutputSlot = -1;

	TArray<FTensorData> SlotData;	// Initializer weights live here (pre-transposed for Gemm/MatMul).
	TArray<bool> SlotIsConst;
	TArray<int32> SlotSize;
	TArray<FNode> Nodes;

	// Preallocated per-slot activation buffers (mutable so Run() stays const and allocation-free).
	mutable TArray<TArray<float>> SlotBuffers;
	mutable int32 MaxBatchCap = 1;
	mutable FCriticalSection ExecLock;
};
