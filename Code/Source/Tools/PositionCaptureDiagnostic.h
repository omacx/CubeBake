#pragma once
#include "CornerViews.h"
#include <cmath>
#include <algorithm>

namespace BoxImpostor::PositionCaptureDiagnostic
{
    // Matches CornerViews.azsli: pixel centers, image-down V, normalized cube coordinates.
    inline Shell::Point Reconstruct(unsigned view,unsigned layout,unsigned x,unsigned y,unsigned size,float depth)
    {
        return CornerViews::Position(view,2.f*(x+.5f)/size-1.f,1.f-2.f*(y+.5f)/size,depth,layout);
    }
    inline double ErrorTexels(Shell::Point reconstructed,Shell::Point local,Shell::Point center,float radius,unsigned size)
    {
        double sum=0;
        for(unsigned a=0;a<3;++a)
        {
            const double delta=(double(local[a])-center[a])/radius-reconstructed[a];
            sum+=delta*delta;
        }
        return std::sqrt(sum)*size*.5;
    }
    struct Statistics
    {
        size_t samples=0,invalid=0,overTolerance=0;
        double sumSquared=0,maximum=0;
        void Add(double error)
        {
            if(!std::isfinite(error)){++invalid;return;}
            ++samples;sumSquared+=error*error;maximum=std::max(maximum,error);
            if(error>.05)++overTolerance;
        }
        double Rms() const {return samples?std::sqrt(sumSquared/samples):0;}
    };
}
