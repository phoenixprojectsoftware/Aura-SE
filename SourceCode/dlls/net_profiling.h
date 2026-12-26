#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <string>

#include "extdll.h"
#include "enginecallback.h"

namespace NetProfiling
{
    using Clock = std::chrono::steady_clock;

    constexpr int MAX_MSG_TYPES = 256;
    constexpr int MAX_PROFILE_CLIENTS = 64;
    constexpr int NUM_DESTINATIONS = 10;

    struct Traffic
    {
        unsigned long long count = 0;
        unsigned long long bytes = 0;

        void Add(unsigned long long size)
        {
            ++count;
            bytes += size;
        }
    };

    struct MsgInfo
    {
        Traffic total;
        Traffic reliable;
        Traffic unreliable;
        unsigned long long peakBytes = 0;
    };

    inline bool IsReliable(int dest)
    {
        return dest == MSG_ONE || dest == MSG_ALL || dest == MSG_PVS_R || dest == MSG_PAS_R;
    }

    inline bool IsUnreliable(int dest)
    {
        return dest == MSG_ONE_UNRELIABLE || dest == MSG_BROADCAST || dest == MSG_PVS || dest == MSG_PAS;
    }

    class Profiler
    {
    private:
        std::array<MsgInfo, MAX_MSG_TYPES + 1> m_Messages{};
        std::array<std::string, MAX_MSG_TYPES + 1> m_Names{};
        std::array<Traffic, NUM_DESTINATIONS + 1> m_Destinations{};
        std::array<Traffic, MAX_PROFILE_CLIENTS + 1> m_Clients{};

        Traffic m_Total{};
        Traffic m_FakeTargets{};

        Clock::time_point m_Start;
        Clock::time_point m_End;

        bool m_bStarted = false;
        bool m_bRecording = false;

        int m_iType = -1;
        int m_iDest = -1;
        int m_iClient = 0;

        bool m_bFakeTarget = false;
        unsigned long long m_iBytes = 0;

    public:
        bool IsRecording() const
        {
            return m_bRecording;
        }

        void RegisterName(int type, const char* name)
        {
            if (type >= 0 && type < MAX_MSG_TYPES && name)
                m_Names[type] = name;
        }

        void Start()
        {
            m_Messages.fill(MsgInfo{});
            m_Destinations.fill(Traffic{});
            m_Clients.fill(Traffic{});

            m_Total = Traffic{};
            m_FakeTargets = Traffic{};

            m_iType = -1;
            m_Start = Clock::now();

            m_bStarted = true;
            m_bRecording = true;
        }

        void Stop()
        {
            m_End = Clock::now();
            m_bRecording = false;
            m_iType = -1;
        }

        void Begin(int dest, int type, edict_t* ed)
        {
            m_iType = type >= 0 && type < MAX_MSG_TYPES ? type : MAX_MSG_TYPES;
            m_iDest = dest;
            m_iBytes = 0;
            m_iClient = 0;
            m_bFakeTarget = false;

            if ((dest == MSG_ONE || dest == MSG_ONE_UNRELIABLE) && ed)
            {
                m_iClient = g_engfuncs.pfnIndexOfEdict(ed);
                m_bFakeTarget = (ed->v.flags & FL_FAKECLIENT) != 0;
            }
        }

        void Write(unsigned long long size)
        {
            if (m_iType >= 0)
                m_iBytes += size;
        }

        void End()
        {
            if (m_iType < 0)
                return;

            MsgInfo& info = m_Messages[m_iType];

            info.total.Add(m_iBytes);

            if (IsReliable(m_iDest))
                info.reliable.Add(m_iBytes);
            else if (IsUnreliable(m_iDest))
                info.unreliable.Add(m_iBytes);

            if (m_iBytes > info.peakBytes)
                info.peakBytes = m_iBytes;

            int destIndex = m_iDest >= 0 && m_iDest < NUM_DESTINATIONS ? m_iDest : NUM_DESTINATIONS;

            m_Destinations[destIndex].Add(m_iBytes);
            m_Total.Add(m_iBytes);

            if (m_iClient > 0 && m_iClient <= MAX_PROFILE_CLIENTS)
                m_Clients[m_iClient].Add(m_iBytes);

            if (m_bFakeTarget)
                m_FakeTargets.Add(m_iBytes);

            m_iType = -1;
        }

        void DumpStats() const
        {
            if (!m_bStarted)
            {
                ALERT(at_console, "[AURA:NET] Start a sample with net_profile_start.\n");
                return;
            }

            double seconds = std::chrono::duration<double>((m_bRecording ? Clock::now() : m_End) - m_Start).count();

            if (seconds <= 0.0)
                seconds = 0.001;

            std::array<int, MAX_MSG_TYPES + 1> order{};

            for (int i = 0; i <= MAX_MSG_TYPES; ++i)
                order[i] = i;

            std::sort(order.begin(), order.end(), [this](int a, int b)
                {
                    return m_Messages[a].total.bytes > m_Messages[b].total.bytes;
                });

            ALERT(at_console, "\n[AURA:NET] Sample: %.2f s (%s)\n", seconds, m_bRecording ? "active" : "stopped");
            ALERT(at_console, "%-18s %8s %10s %10s %10s %10s %10s %8s\n", "TYPE", "COUNT", "BYTES", "BYTES/S", "REL B", "UNREL B", "OTHER B", "PEAK B");

            for (int type : order)
            {
                const MsgInfo& info = m_Messages[type];

                if (!info.total.count)
                    continue;

                const char* name = m_Names[type].empty() ? "UNKNOWN" : m_Names[type].c_str();
                unsigned long long other = info.total.bytes - info.reliable.bytes - info.unreliable.bytes;

                ALERT(at_console, "%-14s(%3d) %8llu %10llu %10.1f %10llu %10llu %10llu %8llu\n", name, type, info.total.count, info.total.bytes, info.total.bytes / seconds, info.reliable.bytes, info.unreliable.bytes, other, info.peakBytes);
            }

            const char* destNames[] =
            {
                "BROADCAST", "ONE", "ALL", "INIT", "PVS",
                "PAS", "PVS_R", "PAS_R", "ONE_UNRELIABLE",
                "SPEC", "UNKNOWN"
            };

            ALERT(at_console, "\n[AURA:NET] Destinations:\n");

            for (int i = 0; i <= NUM_DESTINATIONS; ++i)
            {
                const Traffic& dest = m_Destinations[i];

                if (dest.count)
                    ALERT(at_console, "  %-16s %llu msgs, %llu bytes\n", destNames[i], dest.count, dest.bytes);
            }

            ALERT(at_console, "\n[AURA:NET] Direct client messages by slot:\n");

            for (int i = 1; i <= MAX_PROFILE_CLIENTS; ++i)
            {
                const Traffic& client = m_Clients[i];

                if (client.count)
                    ALERT(at_console, "  Slot %d: %llu msgs, %llu bytes\n", i, client.count, client.bytes);
            }

            ALERT(at_console, "[AURA:NET] Direct to bots: %llu msgs, %llu bytes\n", m_FakeTargets.count, m_FakeTargets.bytes);
            ALERT(at_console, "[AURA:NET] Total: %llu msgs, %llu payload bytes, %.1f msgs/s, %.1f bytes/s\n", m_Total.count, m_Total.bytes, m_Total.count / seconds, m_Total.bytes / seconds);
        }
    };

    inline Profiler& GetProfiler()
    {
        static Profiler profiler;
        return profiler;
    }

    inline enginefuncs_t& Original()
    {
        static enginefuncs_t funcs{};
        return funcs;
    }

    inline auto& OriginalRegUserMsg()
    {
        static decltype(g_engfuncs.pfnRegUserMsg) func = nullptr;
        return func;
    }

    inline int RegUserMsg(const char* name, int size)
    {
        int type = OriginalRegUserMsg()(name, size);
        GetProfiler().RegisterName(type, name);
        return type;
    }

    inline void MessageBegin(int dest, int type, const float* origin, edict_t* ed)
    {
        Original().pfnMessageBegin(dest, type, origin, ed);
        GetProfiler().Begin(dest, type, ed);
    }

    inline void MessageEnd()
    {
        Original().pfnMessageEnd();
        GetProfiler().End();
    }

    inline void WriteByte(int value)
    {
        GetProfiler().Write(1);
        Original().pfnWriteByte(value);
    }

    inline void WriteChar(int value)
    {
        GetProfiler().Write(1);
        Original().pfnWriteChar(value);
    }

    inline void WriteShort(int value)
    {
        GetProfiler().Write(2);
        Original().pfnWriteShort(value);
    }

    inline void WriteLong(int value)
    {
        GetProfiler().Write(4);
        Original().pfnWriteLong(value);
    }

    inline void WriteAngle(float value)
    {
        GetProfiler().Write(1);
        Original().pfnWriteAngle(value);
    }

    inline void WriteCoord(float value)
    {
        GetProfiler().Write(2);
        Original().pfnWriteCoord(value);
    }

    inline void WriteString(const char* value)
    {
        GetProfiler().Write(value ? std::strlen(value) + 1 : 1);
        Original().pfnWriteString(value);
    }

    inline void WriteEntity(int value)
    {
        GetProfiler().Write(2);
        Original().pfnWriteEntity(value);
    }

    inline void Start()
    {
        if (GetProfiler().IsRecording())
        {
            ALERT(at_console, "[AURA:NET] A sample is already active.\n");
            return;
        }

        Original() = g_engfuncs;
        GetProfiler().Start();

        g_engfuncs.pfnMessageBegin = MessageBegin;
        g_engfuncs.pfnMessageEnd = MessageEnd;
        g_engfuncs.pfnWriteByte = WriteByte;
        g_engfuncs.pfnWriteChar = WriteChar;
        g_engfuncs.pfnWriteShort = WriteShort;
        g_engfuncs.pfnWriteLong = WriteLong;
        g_engfuncs.pfnWriteAngle = WriteAngle;
        g_engfuncs.pfnWriteCoord = WriteCoord;
        g_engfuncs.pfnWriteString = WriteString;
        g_engfuncs.pfnWriteEntity = WriteEntity;

        ALERT(at_console, "[AURA:NET] Profiling started.\n");
    }

    inline void Stop()
    {
        if (!GetProfiler().IsRecording())
        {
            ALERT(at_console, "[AURA:NET] No active sample.\n");
            return;
        }

        g_engfuncs.pfnMessageBegin = Original().pfnMessageBegin;
        g_engfuncs.pfnMessageEnd = Original().pfnMessageEnd;
        g_engfuncs.pfnWriteByte = Original().pfnWriteByte;
        g_engfuncs.pfnWriteChar = Original().pfnWriteChar;
        g_engfuncs.pfnWriteShort = Original().pfnWriteShort;
        g_engfuncs.pfnWriteLong = Original().pfnWriteLong;
        g_engfuncs.pfnWriteAngle = Original().pfnWriteAngle;
        g_engfuncs.pfnWriteCoord = Original().pfnWriteCoord;
        g_engfuncs.pfnWriteString = Original().pfnWriteString;
        g_engfuncs.pfnWriteEntity = Original().pfnWriteEntity;

        GetProfiler().Stop();
        GetProfiler().DumpStats();
    }

    inline void Initialize()
    {
        if (g_engfuncs.pfnRegUserMsg != RegUserMsg)
        {
            OriginalRegUserMsg() = g_engfuncs.pfnRegUserMsg;
            g_engfuncs.pfnRegUserMsg = RegUserMsg;
        }

        g_engfuncs.pfnAddServerCommand("net_profile_start", Start);
        g_engfuncs.pfnAddServerCommand("net_profile_stop", Stop);
        g_engfuncs.pfnAddServerCommand("dump_net_stats", []()
            {
                GetProfiler().DumpStats();
            });
    }
}
