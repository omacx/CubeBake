#pragma once
namespace BoxImpostor::BoxCapturePolicy
{
    // Serialized numeric IDs are stable. The retired values are read-only
    // compatibility IDs and never select a new bake.
    constexpr bool IsSupported(unsigned layout) { return layout>=11&&layout<=13; }
    constexpr unsigned SupportedLayout(unsigned layout)
    {
        if(IsSupported(layout))return layout;
        if(layout==0||layout==3)return 12; // Six faces / front-back plus four faces.
        if(layout==1||layout==5)return 13; // Eight corners / octants.
        return 11; // Combined and all experimental repair/surface variants.
    }
    constexpr unsigned RenderLayout(unsigned selected,unsigned baked)
    {
        // Existing processed material determines the decoder; changing the
        // next bake selection must not reinterpret the existing texture.
        if(baked<11)return baked;
        return baked==11?(IsSupported(selected)?selected:11):selected;
    }
}
