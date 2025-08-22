#pragma once
#include "CoreMinimal.h"

namespace RiftNet { class Client; } // from your lib

struct FRiftInput
{
    float MoveX{ 0 }; // -1..1 (A/D)
    float MoveY{ 0 }; // -1..1 (W/S)
    float YawDelta{ 0 };
    float PitchDelta{ 0 };
    bool  Jump{ false };
    bool  RiftStep{ false };
};

struct FRiftEntityState
{
    uint32 EntityId{ 0 };
    FVector Pos{ 0,0,0 };
    float Yaw{ 0 };
};

class FRiftClient final
{
public:
    FRiftClient();
    ~FRiftClient();

    bool Connect(const FString& Host, int32 Port);
    void Disconnect();
    void Tick(double NowSeconds);
    void SendInput(const FRiftInput& Input);

    // Non-owning view of latest snapshot (consume in game thread)
    const TArray<FRiftEntityState>& ConsumeSnapshot();

    int32 GetPingMs() const;

private:
    RiftNet::Client* Impl = nullptr; // your actual client
    TArray<FRiftEntityState> LastSnapshot;
    int32 PingMs{ 0 };
};
