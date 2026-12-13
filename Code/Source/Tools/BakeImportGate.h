#pragma once
#include <algorithm>
namespace BoxImpostor
{
    struct BakeImportGate
    {
        static constexpr float TimeoutSeconds=60.f;
        static bool NeedsAssetRequest(bool sameId, bool hasData)
        { return !sameId || !hasData; }
        static bool BlocksBake(bool pending,float elapsed)
        { return pending && elapsed<TimeoutSeconds; }
        bool CanValidate(bool dependenciesReady,bool correctRevision,bool immutable) const
        { return dependenciesReady && correctRevision && (immutable || refreshed); }
        bool refreshed=false;
        bool referencesRejected=false;
        float retry=0;
        bool RequestRefresh(bool dependenciesReady,bool correctRevision,float seconds)
        {
            retry=std::max(0.f,retry-std::max(0.f,seconds));
            if(!dependenciesReady || (refreshed && correctRevision) || retry>0)return false;
            retry=2.f;return true;
        }
        void OnReload(bool dependenciesReady){refreshed=dependenciesReady;referencesRejected=false;}
        void RejectReferences(){refreshed=false;referencesRejected=true;}
        bool CanCommit(bool dependenciesReady,bool correctRevision)const
        {return refreshed && dependenciesReady && correctRevision;}
    };
}
