// SPDX-FileCopyrightText: Copyright 2023 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later
// Standalone native adaptation: no emulator runtime dependencies.
#pragma once
#include "raw_data.inc"
#include <algorithm>
#include <random>
#include <stdexcept>
#include <cstddef>
namespace nx::mii {
struct CharInfo {
    std::array<u8,16> create_id{};
    Nickname name{};
    u16 null_terminator{};
    FontRegion font_region{};
    FavoriteColor favorite_color{};
    Gender gender{};
    u8 height{};
    u8 build{};
    u8 type{};
    u8 region_move{};
    FacelineType faceline_type{};
    FacelineColor faceline_color{};
    FacelineWrinkle faceline_wrinkle{};
    FacelineMake faceline_make{};
    HairType hair_type{};
    CommonColor hair_color{};
    HairFlip hair_flip{};
    EyeType eye_type{};
    CommonColor eye_color{};
    u8 eye_scale{};
    u8 eye_aspect{};
    u8 eye_rotate{};
    u8 eye_x{};
    u8 eye_y{};
    EyebrowType eyebrow_type{};
    CommonColor eyebrow_color{};
    u8 eyebrow_scale{};
    u8 eyebrow_aspect{};
    u8 eyebrow_rotate{};
    u8 eyebrow_x{};
    u8 eyebrow_y{};
    NoseType nose_type{};
    u8 nose_scale{};
    u8 nose_y{};
    MouthType mouth_type{};
    CommonColor mouth_color{};
    u8 mouth_scale{};
    u8 mouth_aspect{};
    u8 mouth_y{};
    CommonColor beard_color{};
    BeardType beard_type{};
    MustacheType mustache_type{};
    u8 mustache_scale{};
    u8 mustache_y{};
    GlassType glass_type{};
    CommonColor glass_color{};
    u8 glass_scale{};
    u8 glass_y{};
    MoleType mole_type{};
    u8 mole_scale{};
    u8 mole_x{};
    u8 mole_y{};
    u8 padding{};
ValidationResult Verify() const {
    if (std::all_of(create_id.begin(),create_id.end(),[](u8 v){return v==0;})) {
        return ValidationResult::InvalidCreateId;
    }
    if (!name.IsValid()) {
        return ValidationResult::InvalidName;
    }
    if (font_region > FontRegion::Max) {
        return ValidationResult::InvalidFont;
    }
    if (favorite_color > FavoriteColor::Max) {
        return ValidationResult::InvalidColor;
    }
    if (gender > Gender::Max) {
        return ValidationResult::InvalidGender;
    }
    if (height > MaxHeight) {
        return ValidationResult::InvalidHeight;
    }
    if (build > MaxBuild) {
        return ValidationResult::InvalidBuild;
    }
    if (type > MaxType) {
        return ValidationResult::InvalidType;
    }
    if (region_move > MaxRegionMove) {
        return ValidationResult::InvalidRegionMove;
    }
    if (faceline_type > FacelineType::Max) {
        return ValidationResult::InvalidFacelineType;
    }
    if (faceline_color > FacelineColor::Max) {
        return ValidationResult::InvalidFacelineColor;
    }
    if (faceline_wrinkle > FacelineWrinkle::Max) {
        return ValidationResult::InvalidFacelineWrinkle;
    }
    if (faceline_make > FacelineMake::Max) {
        return ValidationResult::InvalidFacelineMake;
    }
    if (hair_type > HairType::Max) {
        return ValidationResult::InvalidHairType;
    }
    if (hair_color > CommonColor::Max) {
        return ValidationResult::InvalidHairColor;
    }
    if (hair_flip > HairFlip::Max) {
        return ValidationResult::InvalidHairFlip;
    }
    if (eye_type > EyeType::Max) {
        return ValidationResult::InvalidEyeType;
    }
    if (eye_color > CommonColor::Max) {
        return ValidationResult::InvalidEyeColor;
    }
    if (eye_scale > MaxEyeScale) {
        return ValidationResult::InvalidEyeScale;
    }
    if (eye_aspect > MaxEyeAspect) {
        return ValidationResult::InvalidEyeAspect;
    }
    if (eye_rotate > MaxEyeRotate) {
        return ValidationResult::InvalidEyeRotate;
    }
    if (eye_x > MaxEyeX) {
        return ValidationResult::InvalidEyeX;
    }
    if (eye_y > MaxEyeY) {
        return ValidationResult::InvalidEyeY;
    }
    if (eyebrow_type > EyebrowType::Max) {
        return ValidationResult::InvalidEyebrowType;
    }
    if (eyebrow_color > CommonColor::Max) {
        return ValidationResult::InvalidEyebrowColor;
    }
    if (eyebrow_scale > MaxEyebrowScale) {
        return ValidationResult::InvalidEyebrowScale;
    }
    if (eyebrow_aspect > MaxEyebrowAspect) {
        return ValidationResult::InvalidEyebrowAspect;
    }
    if (eyebrow_rotate > MaxEyebrowRotate) {
        return ValidationResult::InvalidEyebrowRotate;
    }
    if (eyebrow_x > MaxEyebrowX) {
        return ValidationResult::InvalidEyebrowX;
    }
    if (eyebrow_y < 3 || eyebrow_y - 3 > MaxEyebrowY) {
        return ValidationResult::InvalidEyebrowY;
    }
    if (nose_type > NoseType::Max) {
        return ValidationResult::InvalidNoseType;
    }
    if (nose_scale > MaxNoseScale) {
        return ValidationResult::InvalidNoseScale;
    }
    if (nose_y > MaxNoseY) {
        return ValidationResult::InvalidNoseY;
    }
    if (mouth_type > MouthType::Max) {
        return ValidationResult::InvalidMouthType;
    }
    if (mouth_color > CommonColor::Max) {
        return ValidationResult::InvalidMouthColor;
    }
    if (mouth_scale > MaxMouthScale) {
        return ValidationResult::InvalidMouthScale;
    }
    if (mouth_aspect > MaxMoutAspect) {
        return ValidationResult::InvalidMouthAspect;
    }
    if (mouth_y > MaxMouthY) {
        return ValidationResult::InvalidMoleY;
    }
    if (beard_color > CommonColor::Max) {
        return ValidationResult::InvalidBeardColor;
    }
    if (beard_type > BeardType::Max) {
        return ValidationResult::InvalidBeardType;
    }
    if (mustache_type > MustacheType::Max) {
        return ValidationResult::InvalidMustacheType;
    }
    if (mustache_scale > MaxMustacheScale) {
        return ValidationResult::InvalidMustacheScale;
    }
    if (mustache_y > MaxMustacheY) {
        return ValidationResult::InvalidMustacheY;
    }
    if (glass_type > GlassType::Max) {
        return ValidationResult::InvalidGlassType;
    }
    if (glass_color > CommonColor::Max) {
        return ValidationResult::InvalidGlassColor;
    }
    if (glass_scale > MaxGlassScale) {
        return ValidationResult::InvalidGlassScale;
    }
    if (glass_y > MaxGlassY) {
        return ValidationResult::InvalidGlassY;
    }
    if (mole_type > MoleType::Max) {
        return ValidationResult::InvalidMoleType;
    }
    if (mole_scale > MaxMoleScale) {
        return ValidationResult::InvalidMoleScale;
    }
    if (mole_x > MaxMoleX) {
        return ValidationResult::InvalidMoleX;
    }
    if (mole_y > MaxMoleY) {
        return ValidationResult::InvalidMoleY;
    }
    return ValidationResult::NoErrors;
}
};
static_assert(sizeof(CharInfo)==0x58);
static_assert(offsetof(CharInfo,font_region)==0x26);
struct MiiUtil {
    static inline thread_local std::mt19937_64 engine;
    template<class T> static T GetRandomValue(T lo,T hi){return T(std::uniform_int_distribution<u64>(u64(lo),u64(hi))(engine));}
    template<class T> static T GetRandomValue(T hi){return GetRandomValue<T>({},hi);}
    static std::size_t PickCount(std::size_t count){if(!count||count>47)throw std::invalid_argument("Mii table extent");return GetRandomValue<std::size_t>(count-1);}
};
template<unsigned Width>struct Field {
    u32 value{};void Assign(u32 v){value=v&((u32(1)<<Width)-1);}u32 Value()const{return value;}operator u32()const{return value;}
};
class CoreData {
public:
struct Data {
Field<8> hair_type;
Field<7> height;
Field<1> mole_type;
Field<7> build;
Field<1> hair_flip;
Field<7> hair_color;
Field<1> type;
Field<7> eye_color;
Field<1> gender;
Field<7> eyebrow_color;
Field<7> mouth_color;
Field<7> beard_color;
Field<7> glasses_color;
Field<6> eye_type;
Field<2> region_move;
Field<6> mouth_type;
Field<2> font_region;
Field<5> eye_y;
Field<3> glasses_scale;
Field<5> eyebrow_type;
Field<3> mustache_type;
Field<5> nose_type;
Field<3> beard_type;
Field<5> nose_y;
Field<3> mouth_aspect;
Field<5> mouth_y;
Field<3> eyebrow_aspect;
Field<5> mustache_y;
Field<3> eye_rotate;
Field<5> glasses_y;
Field<3> eye_aspect;
Field<5> mole_x;
Field<3> eye_scale;
Field<5> mole_y;
Field<5> glasses_type;
Field<4> favorite_color;
Field<4> faceline_type;
Field<4> faceline_color;
Field<4> faceline_wrinkle;
Field<4> faceline_makeup;
Field<4> eye_x;
Field<4> eyebrow_scale;
Field<4> eyebrow_rotate;
Field<4> eyebrow_x;
Field<4> eyebrow_y;
Field<4> nose_scale;
Field<4> mouth_scale;
Field<4> mustache_scale;
Field<4> mole_scale;
}data;
Nickname name;
void SetDefault() {
    data = {};
    name = GetDefaultNickname();
}
void BuildRandom(Age age, Gender gender, Race race) {
    if (gender == Gender::All) {
        gender = MiiUtil::GetRandomValue(Gender::Max);
    }

    if (age == Age::All) {
        const auto random{MiiUtil::GetRandomValue<int>(10)};
        if (random >= 8) {
            age = Age::Old;
        } else if (random >= 4) {
            age = Age::Normal;
        } else {
            age = Age::Young;
        }
    }

    if (race == Race::All) {
        const auto random{MiiUtil::GetRandomValue<int>(10)};
        if (random >= 8) {
            race = Race::Black;
        } else if (random >= 4) {
            race = Race::White;
        } else {
            race = Race::Asian;
        }
    }

    SetDefault();
    SetGender(gender);
    SetFavoriteColor(MiiUtil::GetRandomValue(FavoriteColor::Max));
    SetRegionMove(0);
    SetFontRegion(FontRegion::Standard);
    SetType(0);
    SetHeight(64);
    SetBuild(64);

    u32 axis_y{};
    if (gender == Gender::Female && age == Age::Young) {
        axis_y = MiiUtil::GetRandomValue<u32>(3);
    }

    const std::size_t index{3 * static_cast<std::size_t>(age) +
                            9 * static_cast<std::size_t>(gender) + static_cast<std::size_t>(race)};

    const auto& faceline_type_info{RawData::RandomMiiFaceline.at(index)};
    const auto& faceline_color_info{RawData::RandomMiiFacelineColor.at(
        3 * static_cast<std::size_t>(gender) + static_cast<std::size_t>(race))};
    const auto& faceline_wrinkle_info{RawData::RandomMiiFacelineWrinkle.at(index)};
    const auto& faceline_makeup_info{RawData::RandomMiiFacelineMakeup.at(index)};
    const auto& hair_type_info{RawData::RandomMiiHairType.at(index)};
    const auto& hair_color_info{RawData::RandomMiiHairColor.at(3 * static_cast<std::size_t>(race) +
                                                               static_cast<std::size_t>(age))};
    const auto& eye_type_info{RawData::RandomMiiEyeType.at(index)};
    const auto& eye_color_info{RawData::RandomMiiEyeColor.at(static_cast<std::size_t>(race))};
    const auto& eyebrow_type_info{RawData::RandomMiiEyebrowType.at(index)};
    const auto& nose_type_info{RawData::RandomMiiNoseType.at(index)};
    const auto& mouth_type_info{RawData::RandomMiiMouthType.at(index)};
    const auto& glasses_type_info{RawData::RandomMiiGlassType.at(static_cast<std::size_t>(age))};

    data.faceline_type.Assign(
        faceline_type_info
            .values[MiiUtil::PickCount(faceline_type_info.values_count)]);
    data.faceline_color.Assign(
        faceline_color_info
            .values[MiiUtil::PickCount(faceline_color_info.values_count)]);
    data.faceline_wrinkle.Assign(
        faceline_wrinkle_info
            .values[MiiUtil::PickCount(faceline_wrinkle_info.values_count)]);
    data.faceline_makeup.Assign(
        faceline_makeup_info
            .values[MiiUtil::PickCount(faceline_makeup_info.values_count)]);

    data.hair_type.Assign(
        hair_type_info.values[MiiUtil::PickCount(hair_type_info.values_count)]);
    SetHairColor(RawData::GetHairColorFromVer3(
        hair_color_info
            .values[MiiUtil::PickCount(hair_color_info.values_count)]));
    SetHairFlip(MiiUtil::GetRandomValue(HairFlip::Max));

    data.eye_type.Assign(
        eye_type_info.values[MiiUtil::PickCount(eye_type_info.values_count)]);

    const auto eye_rotate_1{gender != Gender::Male ? 4 : 2};
    const auto eye_rotate_2{gender != Gender::Male ? 3 : 4};
    const auto eye_rotate_offset{32 - RawData::EyeRotateLookup[eye_rotate_1] + eye_rotate_2};
    const auto eye_rotate{32 - RawData::EyeRotateLookup[data.eye_type]};

    SetEyeColor(RawData::GetEyeColorFromVer3(
        eye_color_info.values[MiiUtil::PickCount(eye_color_info.values_count)]));
    SetEyeScale(4);
    SetEyeAspect(3);
    SetEyeRotate(static_cast<u8>(eye_rotate_offset - eye_rotate));
    SetEyeX(2);
    SetEyeY(static_cast<u8>(axis_y + 12));

    data.eyebrow_type.Assign(
        eyebrow_type_info
            .values[MiiUtil::PickCount(eyebrow_type_info.values_count)]);

    const auto eyebrow_rotate_1{race == Race::Asian ? 6 : 0};
    const auto eyebrow_y{race == Race::Asian ? 6 : 7};
    const auto eyebrow_rotate_offset{32 - RawData::EyebrowRotateLookup[eyebrow_rotate_1] + 6};
    const auto eyebrow_rotate{
        32 - RawData::EyebrowRotateLookup[static_cast<std::size_t>(data.eyebrow_type.Value())]};

    SetEyebrowColor(GetHairColor());
    SetEyebrowScale(4);
    SetEyebrowAspect(3);
    SetEyebrowRotate(static_cast<u8>(eyebrow_rotate_offset - eyebrow_rotate));
    SetEyebrowX(2);
    SetEyebrowY(static_cast<u8>(axis_y + eyebrow_y));

    data.nose_type.Assign(
        nose_type_info.values[MiiUtil::PickCount(nose_type_info.values_count)]);
    SetNoseScale(gender == Gender::Female ? 3 : 4);
    SetNoseY(static_cast<u8>(axis_y + 9));

    const auto mouth_color{gender == Gender::Female ? MiiUtil::GetRandomValue<int>(4) : 0};

    data.mouth_type.Assign(
        mouth_type_info.values[MiiUtil::PickCount(mouth_type_info.values_count)]);
    SetMouthColor(RawData::GetMouthColorFromVer3(mouth_color));
    SetMouthScale(4);
    SetMouthAspect(3);
    SetMouthY(static_cast<u8>(axis_y + 13));

    SetBeardColor(GetHairColor());
    SetMustacheScale(4);

    if (gender == Gender::Male && age != Age::Young && MiiUtil::GetRandomValue<int>(10) < 2) {
        const auto mustache_and_beard_flag{MiiUtil::GetRandomValue(BeardAndMustacheFlag::All)};

        auto beard_type{BeardType::None};
        auto mustache_type{MustacheType::None};

        if ((mustache_and_beard_flag & BeardAndMustacheFlag::Beard) ==
            BeardAndMustacheFlag::Beard) {
            beard_type = MiiUtil::GetRandomValue(BeardType::Min, BeardType::Max);
        }

        if ((mustache_and_beard_flag & BeardAndMustacheFlag::Mustache) ==
            BeardAndMustacheFlag::Mustache) {
            mustache_type = MiiUtil::GetRandomValue(MustacheType::Min, MustacheType::Max);
        }

        SetMustacheType(mustache_type);
        SetBeardType(beard_type);
        SetMustacheY(10);
    } else {
        SetMustacheType(MustacheType::None);
        SetBeardType(BeardType::None);
        SetMustacheY(static_cast<u8>(axis_y + 10));
    }

    const auto glasses_type_start{MiiUtil::GetRandomValue<std::size_t>(100)};
    u8 glasses_type{};
    while (glasses_type_start < glasses_type_info.values[glasses_type]) {
        if (++glasses_type >= glasses_type_info.values_count) {
            glasses_type = 0;
            break;
        }
    }

    SetGlassType(static_cast<GlassType>(glasses_type));
    SetGlassColor(RawData::GetGlassColorFromVer3(0));
    SetGlassScale(4);
    SetGlassY(static_cast<u8>(axis_y + 10));

    SetMoleType(MoleType::None);
    SetMoleScale(4);
    SetMoleX(2);
    SetMoleY(20);
}
void SetFontRegion(FontRegion value) {
    data.font_region.Assign(static_cast<u32>(value));
}
void SetFavoriteColor(FavoriteColor value) {
    data.favorite_color.Assign(static_cast<u32>(value));
}
void SetGender(Gender value) {
    data.gender.Assign(static_cast<u32>(value));
}
void SetHeight(u8 value) {
    data.height.Assign(value);
}
void SetBuild(u8 value) {
    data.build.Assign(value);
}
void SetType(u8 value) {
    data.type.Assign(value);
}
void SetRegionMove(u8 value) {
    data.region_move.Assign(value);
}
void SetFacelineType(FacelineType value) {
    data.faceline_type.Assign(static_cast<u32>(value));
}
void SetFacelineColor(FacelineColor value) {
    data.faceline_color.Assign(static_cast<u32>(value));
}
void SetFacelineWrinkle(FacelineWrinkle value) {
    data.faceline_wrinkle.Assign(static_cast<u32>(value));
}
void SetFacelineMake(FacelineMake value) {
    data.faceline_makeup.Assign(static_cast<u32>(value));
}
void SetHairType(HairType value) {
    data.hair_type.Assign(static_cast<u32>(value));
}
void SetHairColor(CommonColor value) {
    data.hair_color.Assign(static_cast<u32>(value));
}
void SetHairFlip(HairFlip value) {
    data.hair_flip.Assign(static_cast<u32>(value));
}
void SetEyeType(EyeType value) {
    data.eye_type.Assign(static_cast<u32>(value));
}
void SetEyeColor(CommonColor value) {
    data.eye_color.Assign(static_cast<u32>(value));
}
void SetEyeScale(u8 value) {
    data.eye_scale.Assign(value);
}
void SetEyeAspect(u8 value) {
    data.eye_aspect.Assign(value);
}
void SetEyeRotate(u8 value) {
    data.eye_rotate.Assign(value);
}
void SetEyeX(u8 value) {
    data.eye_x.Assign(value);
}
void SetEyeY(u8 value) {
    data.eye_y.Assign(value);
}
void SetEyebrowType(EyebrowType value) {
    data.eyebrow_type.Assign(static_cast<u32>(value));
}
void SetEyebrowColor(CommonColor value) {
    data.eyebrow_color.Assign(static_cast<u32>(value));
}
void SetEyebrowScale(u8 value) {
    data.eyebrow_scale.Assign(value);
}
void SetEyebrowAspect(u8 value) {
    data.eyebrow_aspect.Assign(value);
}
void SetEyebrowRotate(u8 value) {
    data.eyebrow_rotate.Assign(value);
}
void SetEyebrowX(u8 value) {
    data.eyebrow_x.Assign(value);
}
void SetEyebrowY(u8 value) {
    data.eyebrow_y.Assign(value);
}
void SetNoseType(NoseType value) {
    data.nose_type.Assign(static_cast<u32>(value));
}
void SetNoseScale(u8 value) {
    data.nose_scale.Assign(value);
}
void SetNoseY(u8 value) {
    data.nose_y.Assign(value);
}
void SetMouthType(MouthType value) {
    data.mouth_type.Assign(static_cast<u32>(value));
}
void SetMouthColor(CommonColor value) {
    data.mouth_color.Assign(static_cast<u32>(value));
}
void SetMouthScale(u8 value) {
    data.mouth_scale.Assign(value);
}
void SetMouthAspect(u8 value) {
    data.mouth_aspect.Assign(value);
}
void SetMouthY(u8 value) {
    data.mouth_y.Assign(value);
}
void SetBeardColor(CommonColor value) {
    data.beard_color.Assign(static_cast<u32>(value));
}
void SetBeardType(BeardType value) {
    data.beard_type.Assign(static_cast<u32>(value));
}
void SetMustacheType(MustacheType value) {
    data.mustache_type.Assign(static_cast<u32>(value));
}
void SetMustacheScale(u8 value) {
    data.mustache_scale.Assign(value);
}
void SetMustacheY(u8 value) {
    data.mustache_y.Assign(value);
}
void SetGlassType(GlassType value) {
    data.glasses_type.Assign(static_cast<u32>(value));
}
void SetGlassColor(CommonColor value) {
    data.glasses_color.Assign(static_cast<u32>(value));
}
void SetGlassScale(u8 value) {
    data.glasses_scale.Assign(value);
}
void SetGlassY(u8 value) {
    data.glasses_y.Assign(value);
}
void SetMoleType(MoleType value) {
    data.mole_type.Assign(static_cast<u32>(value));
}
void SetMoleScale(u8 value) {
    data.mole_scale.Assign(value);
}
void SetMoleX(u8 value) {
    data.mole_x.Assign(value);
}
void SetMoleY(u8 value) {
    data.mole_y.Assign(value);
}
void SetNickname(Nickname nickname) {
    name = nickname;
}
CommonColor GetHairColor()const{return static_cast<CommonColor>(data.hair_color.Value());}
Nickname GetDefaultNickname()const{return {u'n',u'o',u' ',u'n',u'a',u'm',u'e'};}
};
inline CharInfo finish_char_info(const CoreData& core,std::array<u8,16> id){
CharInfo out{};out.create_id=id;out.create_id[6]=(out.create_id[6]&15)|0x40;out.create_id[8]=(out.create_id[8]&63)|0x80;out.name=core.name;
out.font_region=static_cast<decltype(out.font_region)>(core.data.font_region.Value());
out.favorite_color=static_cast<decltype(out.favorite_color)>(core.data.favorite_color.Value());
out.gender=static_cast<decltype(out.gender)>(core.data.gender.Value());
out.height=static_cast<decltype(out.height)>(core.data.height.Value());
out.build=static_cast<decltype(out.build)>(core.data.build.Value());
out.type=static_cast<decltype(out.type)>(core.data.type.Value());
out.region_move=static_cast<decltype(out.region_move)>(core.data.region_move.Value());
out.faceline_type=static_cast<decltype(out.faceline_type)>(core.data.faceline_type.Value());
out.faceline_color=static_cast<decltype(out.faceline_color)>(core.data.faceline_color.Value());
out.faceline_wrinkle=static_cast<decltype(out.faceline_wrinkle)>(core.data.faceline_wrinkle.Value());
out.faceline_make=static_cast<decltype(out.faceline_make)>(core.data.faceline_makeup.Value());
out.hair_type=static_cast<decltype(out.hair_type)>(core.data.hair_type.Value());
out.hair_color=static_cast<decltype(out.hair_color)>(core.data.hair_color.Value());
out.hair_flip=static_cast<decltype(out.hair_flip)>(core.data.hair_flip.Value());
out.eye_type=static_cast<decltype(out.eye_type)>(core.data.eye_type.Value());
out.eye_color=static_cast<decltype(out.eye_color)>(core.data.eye_color.Value());
out.eye_scale=static_cast<decltype(out.eye_scale)>(core.data.eye_scale.Value());
out.eye_aspect=static_cast<decltype(out.eye_aspect)>(core.data.eye_aspect.Value());
out.eye_rotate=static_cast<decltype(out.eye_rotate)>(core.data.eye_rotate.Value());
out.eye_x=static_cast<decltype(out.eye_x)>(core.data.eye_x.Value());
out.eye_y=static_cast<decltype(out.eye_y)>(core.data.eye_y.Value());
out.eyebrow_type=static_cast<decltype(out.eyebrow_type)>(core.data.eyebrow_type.Value());
out.eyebrow_color=static_cast<decltype(out.eyebrow_color)>(core.data.eyebrow_color.Value());
out.eyebrow_scale=static_cast<decltype(out.eyebrow_scale)>(core.data.eyebrow_scale.Value());
out.eyebrow_aspect=static_cast<decltype(out.eyebrow_aspect)>(core.data.eyebrow_aspect.Value());
out.eyebrow_rotate=static_cast<decltype(out.eyebrow_rotate)>(core.data.eyebrow_rotate.Value());
out.eyebrow_x=static_cast<decltype(out.eyebrow_x)>(core.data.eyebrow_x.Value());
out.eyebrow_y=static_cast<decltype(out.eyebrow_y)>(core.data.eyebrow_y.Value()+3);
out.nose_type=static_cast<decltype(out.nose_type)>(core.data.nose_type.Value());
out.nose_scale=static_cast<decltype(out.nose_scale)>(core.data.nose_scale.Value());
out.nose_y=static_cast<decltype(out.nose_y)>(core.data.nose_y.Value());
out.mouth_type=static_cast<decltype(out.mouth_type)>(core.data.mouth_type.Value());
out.mouth_color=static_cast<decltype(out.mouth_color)>(core.data.mouth_color.Value());
out.mouth_scale=static_cast<decltype(out.mouth_scale)>(core.data.mouth_scale.Value());
out.mouth_aspect=static_cast<decltype(out.mouth_aspect)>(core.data.mouth_aspect.Value());
out.mouth_y=static_cast<decltype(out.mouth_y)>(core.data.mouth_y.Value());
out.beard_color=static_cast<decltype(out.beard_color)>(core.data.beard_color.Value());
out.beard_type=static_cast<decltype(out.beard_type)>(core.data.beard_type.Value());
out.mustache_type=static_cast<decltype(out.mustache_type)>(core.data.mustache_type.Value());
out.mustache_scale=static_cast<decltype(out.mustache_scale)>(core.data.mustache_scale.Value());
out.mustache_y=static_cast<decltype(out.mustache_y)>(core.data.mustache_y.Value());
out.glass_type=static_cast<decltype(out.glass_type)>(core.data.glasses_type.Value());
out.glass_color=static_cast<decltype(out.glass_color)>(core.data.glasses_color.Value());
out.glass_scale=static_cast<decltype(out.glass_scale)>(core.data.glasses_scale.Value());
out.glass_y=static_cast<decltype(out.glass_y)>(core.data.glasses_y.Value());
out.mole_type=static_cast<decltype(out.mole_type)>(core.data.mole_type.Value());
out.mole_scale=static_cast<decltype(out.mole_scale)>(core.data.mole_scale.Value());
out.mole_x=static_cast<decltype(out.mole_x)>(core.data.mole_x.Value());
out.mole_y=static_cast<decltype(out.mole_y)>(core.data.mole_y.Value());
if(out.Verify()!=ValidationResult::NoErrors)throw std::runtime_error("generated Mii validation failed");return out;
}
inline CharInfo build_random(u32 age,u32 gender,u32 race,u64 seed,std::array<u8,16> id){
 if(age>3||gender>2||race>3)throw std::invalid_argument("Mii random descriptor");
 MiiUtil::engine.seed(seed);CoreData core;core.BuildRandom(Age(age),Gender(gender),Race(race));return finish_char_info(core,id);
}
inline CharInfo build_default(u32 mii_index,std::array<u8,16> id){
if(mii_index>=RawData::DefaultMii.size())throw std::invalid_argument("Mii preset index");CoreData core;

    const auto& default_mii = RawData::DefaultMii[mii_index];
    core.SetDefault();

    core.SetFacelineType(static_cast<FacelineType>(default_mii.face_type));
    core.SetFacelineColor(
        RawData::GetFacelineColorFromVer3(static_cast<u8>(default_mii.face_color)));
    core.SetFacelineWrinkle(static_cast<FacelineWrinkle>(default_mii.face_wrinkle));
    core.SetFacelineMake(static_cast<FacelineMake>(default_mii.face_makeup));

    core.SetHairType(static_cast<HairType>(default_mii.hair_type));
    core.SetHairColor(RawData::GetHairColorFromVer3(static_cast<u8>(default_mii.hair_color)));
    core.SetHairFlip(static_cast<HairFlip>(default_mii.hair_flip));
    core.SetEyeType(static_cast<EyeType>(default_mii.eye_type));
    core.SetEyeColor(RawData::GetEyeColorFromVer3(static_cast<u8>(default_mii.eye_color)));
    core.SetEyeScale(static_cast<u8>(default_mii.eye_scale));
    core.SetEyeAspect(static_cast<u8>(default_mii.eye_aspect));
    core.SetEyeRotate(static_cast<u8>(default_mii.eye_rotate));
    core.SetEyeX(static_cast<u8>(default_mii.eye_x));
    core.SetEyeY(static_cast<u8>(default_mii.eye_y));

    core.SetEyebrowType(static_cast<EyebrowType>(default_mii.eyebrow_type));
    core.SetEyebrowColor(
        RawData::GetHairColorFromVer3(static_cast<u8>(default_mii.eyebrow_color)));
    core.SetEyebrowScale(static_cast<u8>(default_mii.eyebrow_scale));
    core.SetEyebrowAspect(static_cast<u8>(default_mii.eyebrow_aspect));
    core.SetEyebrowRotate(static_cast<u8>(default_mii.eyebrow_rotate));
    core.SetEyebrowX(static_cast<u8>(default_mii.eyebrow_x));
    core.SetEyebrowY(static_cast<u8>(default_mii.eyebrow_y - 3));

    core.SetNoseType(static_cast<NoseType>(default_mii.nose_type));
    core.SetNoseScale(static_cast<u8>(default_mii.nose_scale));
    core.SetNoseY(static_cast<u8>(default_mii.nose_y));

    core.SetMouthType(static_cast<MouthType>(default_mii.mouth_type));
    core.SetMouthColor(
        RawData::GetMouthColorFromVer3(static_cast<u8>(default_mii.mouth_color)));
    core.SetMouthScale(static_cast<u8>(default_mii.mouth_scale));
    core.SetMouthAspect(static_cast<u8>(default_mii.mouth_aspect));
    core.SetMouthY(static_cast<u8>(default_mii.mouth_y));

    core.SetMustacheType(static_cast<MustacheType>(default_mii.mustache_type));
    core.SetBeardType(static_cast<BeardType>(default_mii.beard_type));
    core.SetBeardColor(
        RawData::GetHairColorFromVer3(static_cast<u8>(default_mii.beard_color)));
    core.SetMustacheScale(static_cast<u8>(default_mii.mustache_scale));
    core.SetMustacheY(static_cast<u8>(default_mii.mustache_y));

    core.SetGlassType(static_cast<GlassType>(default_mii.glasses_type));
    core.SetGlassColor(
        RawData::GetGlassColorFromVer3(static_cast<u8>(default_mii.glasses_color)));
    core.SetGlassScale(static_cast<u8>(default_mii.glasses_scale));
    core.SetGlassY(static_cast<u8>(default_mii.glasses_y));

    core.SetMoleType(static_cast<MoleType>(default_mii.mole_type));
    core.SetMoleScale(static_cast<u8>(default_mii.mole_scale));
    core.SetMoleX(static_cast<u8>(default_mii.mole_x));
    core.SetMoleY(static_cast<u8>(default_mii.mole_y));

    core.SetHeight(static_cast<u8>(default_mii.height));
    core.SetBuild(static_cast<u8>(default_mii.weight));
    core.SetGender(static_cast<Gender>(default_mii.gender));
    core.SetFavoriteColor(static_cast<FavoriteColor>(default_mii.favorite_color));
    core.SetRegionMove(static_cast<u8>(default_mii.region_move));
    core.SetFontRegion(static_cast<FontRegion>(default_mii.font_region));
    core.SetType(static_cast<u8>(default_mii.type));
    core.SetNickname(default_mii.nickname);

return finish_char_info(core,id);
}
struct CharInfoElement {CharInfo info{};u32 source=1;};
static_assert(sizeof(CharInfoElement)==0x5c);
}
