#pragma once

// Minimal, zero-dependency, deterministic float32 ONNX-protobuf MLP evaluator.
// Used as the fallback runtime on platforms where NNERuntimeORTCpu is unavailable (Android).
// Supports: Gemm, MatMul, Add, Sub, Mul, Div, Elu, Relu, Tanh, Sigmoid, Clip.
// Preallocates ping-pong scratch buffers on Load() so Run() performs zero heap allocations.

#include "CoreMinimal.h"

class PORACEUNREAL_API FRaceOnnxMlp
{
public:
	bool Load(TArrayView<const uint8> OnnxBytes, FString* OutError = nullptr);
	bool IsValid() const { return bValid; }
	int32 GetInputSize() const { return NumIn; }
	int32 GetOutputSize() const { return NumOut; }
	bool Run(const float* InObs, float* OutAction, int32 NumAction) const;

private:
	enum class EOp : uint8
	{
		Gemm,
		MatMul,
		Add,
		Sub,
		Mul,
		Div,
		Elu,
		Relu,
		Tanh,
		Sigmoid,
		Clip,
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

	TArray<FTensorData> SlotData;	// Initializer weights live here; activation slots are sized for scratch.
	TArray<bool> SlotIsConst;
	TArray<int32> SlotSize;
	TArray<FNode> Nodes;

	// Preallocated per-slot activation buffers (mutable so Run() stays const and allocation-free).
	mutable TArray<TArray<float>> SlotBuffers;
};
