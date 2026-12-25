// Covers the parts of reflection.h's Property/PropertyCollection/Class
// API that test_reflection.cpp doesn't reach - test_reflection.cpp is all
// MemberPtr-backed properties (a real pointer-to-data-member always
// exists); everything here is reachable only through accessor *methods*
// (get()/set() by value, a mutable-reference-returning getter, a
// possibly-null pointer getter+setter, or add/remove/count/getAt with no
// real container object at all) - the shapes ClassBuilder<T>::property()'s
// getter/setter overload and ::propertyCollection() exist for, and the
// ones examples/reflection2.cpp actually exercises live against the real
// View/Frame/Application hierarchy. ObjectWriter/ObjectReader (the JSON5
// read/write pipeline built on top of this) are mostly deliberately out of
// scope here - see reflection2.cpp's own demoWriter()/demoRoundTrip() for
// that coverage instead - with one exception near the bottom of this file:
// ClassWriter::enterInstance()/exitInstance()'s cycle guard (reflection.h)
// only actually does anything through a real ObjectWriter/ObjectReader (the
// one concrete implementation that tracks in-progress instances), so
// proving it stops an infinite recursion needs the real read/write pipeline
// after all.

// newui/newui.h must be the first include in this file - it defines
// NOMINMAX before anything pulls in <windows.h> for the first time. See
// test_shapes.cpp's own copy of this comment / feedback_no_std_minmax
// (memory) / utils.h's own doc comment for why.
#include "newui/newui.h"
#include "newui/win32/winheaders.h"
#include "newui/reflection.h"
#include "newui/reflectionio.h"
#include "newui/color.h"
#include "newui/controls.h"
#include "newui/subview.h"
#include "newui/uicolormanager.h"
#include "newui/viewstyle.h"

#include <any>
#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

using namespace newui::reflection;

namespace {

// RefGetter target - reachable only via a live-reference-returning
// accessor pair (overloaded on constness, so selectOverload<>() is
// needed to register the mutable one - see RefGetterPropertyIsAddressable
// AndLive below), never a raw data member.
struct Gear {
    float ratio = 0.0f;
};

// PropertyCollection element (via Sprocket's add/remove/count/getAt) and
// PtrGetter/PtrSetter element (via Sprocket's optionalCog()/setOptionalCog()) -
// a plain public-field struct is enough; nothing here needs Cog to be
// separately reflected (that's only needed for ObjectReader's own
// nested-Class recursion, not for driving Property/PropertyCollection
// directly the way every test below does).
struct Cog {
    Cog() = default;
    explicit Cog(int t) : teeth(t) {}
    int teeth = 0;
};

class Sprocket {
public:
    Sprocket() = default;

    // RefGetter + selectOverload target - overloaded on constness.
    Gear& gear() { return gear_; }
    const Gear& gear() const { return gear_; }

    // PtrGetter/PtrSetter + selectOverload target - optional (starts
    // null), reassigned via a real setter, never copied into a
    // gettable/addressable Cog member.
    Cog* optionalCog() { return optionalCog_; }
    const Cog* optionalCog() const { return optionalCog_; }
    void setOptionalCog(Cog* cog) { optionalCog_ = cog; }

    // Getter/Setter by value - unambiguous (not overloaded), so no
    // selectOverload<>() wrapper is needed to register it.
    std::string label() const { return label_; }
    void setLabel(const std::string& label) { label_ = label; }

    // Getter-only (no setter anywhere) - read-only through reflection by
    // design, same as View::isVisible()/bounds() before a subclass adds
    // a real setter.
    int fixedId() const { return fixedId_; }

    // No real container anywhere - just add/remove/count/getAt, the
    // exact shape ClassBuilder::propertyCollection() exists for (see
    // View::childViews()/addChild()/removeChild() in the real codebase).
    std::size_t cogCount() const { return cogs_.size(); }
    Cog* cogAt(std::size_t index) const { return cogs_.at(index); }
    void addCog(Cog* cog) { cogs_.push_back(cog); }
    void removeCog(Cog* cog) {
        for (auto it = cogs_.begin(); it != cogs_.end(); ++it) {
            if (*it == cog) {
                cogs_.erase(it);
                return;
            }
        }
    }

private:
    Gear gear_;
    Cog* optionalCog_ = nullptr;
    std::string label_ = "default";
    int fixedId_ = 42;
    std::vector<Cog*> cogs_;
};

const Class* RegisterAndGetSprocketClass() {
    static const Class* registered = [] {
        ClassBuilder<Sprocket> builder;
        builder.clazz()
            .property("gear", Scope::Public, selectOverload<Gear&(Sprocket::*)()>(&Sprocket::gear))
            .property("optionalCog", Scope::Public,
                selectOverload<Cog*(Sprocket::*)()>(&Sprocket::optionalCog),
                &Sprocket::setOptionalCog)
            .property("label", Scope::Public, &Sprocket::label, &Sprocket::setLabel)
            .property("fixedId", Scope::Public, &Sprocket::fixedId)
            .propertyCollectionByCountAndIndex("cogs", Scope::Public,
                &Sprocket::cogCount, &Sprocket::cogAt,
                &Sprocket::addCog, &Sprocket::removeCog)
            .constructor<>();
        ReflectionRegistry::registerClass(builder);
        return classinfo(typeid(Sprocket));
    }();
    return registered;
}

}  // namespace

// ---------------------------------------------------------------------
// selectOverload<>() itself - independent of ClassBuilder, since it's a
// standalone template (reflection.h's own "disambiguates a bare
// &Class::method when method is overloaded" helper, same idiom as Qt's
// qOverload<>() or RTTR's select_overload<>()).
// ---------------------------------------------------------------------

TEST(ReflectionIO, SelectOverloadPicksTheNamedSignature) {
    auto fn = selectOverload<Gear&(Sprocket::*)()>(&Sprocket::gear);

    Sprocket s;
    Gear& g = (s.*fn)();
    g.ratio = 5.0f;

    EXPECT_FLOAT_EQ(s.gear().ratio, 5.0f);
}

// ---------------------------------------------------------------------
// RefGetter mode - ClassBuilder::property() routes here when the getter
// returns a genuine mutable T& and no setter was given (see its own
// comment on the three shapes a getter's return type can select).
// ---------------------------------------------------------------------

TEST(ReflectionIO, RefGetterPropertyIsAddressableAndLive) {
    const Class* sprocketClass = RegisterAndGetSprocketClass();
    const Property* gearProp = sprocketClass->property("gear");
    Sprocket s;

    EXPECT_TRUE(gearProp->isAddressable());

    // address() is a live pointer into s, not a boxed copy - mutating
    // through it changes s.gear() itself.
    auto* gearAddress = static_cast<Gear*>(gearProp->address(&s));
    gearAddress->ratio = 2.5f;
    EXPECT_FLOAT_EQ(s.gear().ratio, 2.5f);

    EXPECT_FLOAT_EQ(gearProp->getAs<Gear>(&s).ratio, 2.5f);
}

TEST(ReflectionIO, TypedPropertyGetTypedSetTypedBypassAnyBoxing) {
    RegisterAndGetSprocketClass();
    const auto* gearProp = dynamic_cast<const TypedProperty<Sprocket, Gear>*>(
        classinfo(typeid(Sprocket))->property("gear"));
    ASSERT_NE(gearProp, nullptr);

    Sprocket s;
    // getTyped() is a live reference - no std::any round trip, so
    // mutating through it changes s directly, same as address() does.
    gearProp->getTyped(s).ratio = 3.0f;
    EXPECT_FLOAT_EQ(s.gear().ratio, 3.0f);

    // setTyped() (like set()) only ever writes through a real setter -
    // member_/ptrSetter_/setter_ - never by assigning through a bare
    // RefGetter, even though it's addressable (see TypedProperty::set()'s
    // own "never improvise a set out of a bare getter" comment). "gear"
    // was registered getter-only, so this is silently a no-op, not a
    // write - the live-reference route above is the only way to mutate
    // a RefGetter-only property.
    gearProp->setTyped(s, Gear{9.0f});
    EXPECT_FLOAT_EQ(s.gear().ratio, 3.0f);
}

// ---------------------------------------------------------------------
// PtrGetter/PtrSetter mode - selected when the getter returns ValueT*
// (an *optional* nested object, unlike RefGetter's always-present one).
// Always CreatedOnHeap (see TypedProperty's own comment on why a
// PtrGetter property is never treated as "already-live storage to edit
// in place" the way MemberPtr/RefGetter are).
// ---------------------------------------------------------------------

TEST(ReflectionIO, PtrGetterPropertyIsNullSafeBeforeAnyCogIsSet) {
    const Class* sprocketClass = RegisterAndGetSprocketClass();
    const Property* cogProp = sprocketClass->property("optionalCog");
    Sprocket s;

    EXPECT_TRUE(cogProp->isAddressable());
    EXPECT_TRUE(cogProp->shouldCreateOnHeap());
    EXPECT_EQ(cogProp->address(&s), nullptr);
    EXPECT_FALSE(cogProp->get(&s).has_value());
}

TEST(ReflectionIO, PtrGetterPropertyReadsThroughOnceSet) {
    const Class* sprocketClass = RegisterAndGetSprocketClass();
    const Property* cogProp = sprocketClass->property("optionalCog");
    Sprocket s;
    Cog cog(12);
    s.setOptionalCog(&cog);

    EXPECT_EQ(cogProp->address(&s), &cog);
    EXPECT_EQ(cogProp->getAs<Cog>(&s).teeth, 12);
}

// set() on a PtrGetter/PtrSetter property means "point at this other
// object" (a ValueT* payload), not "copy a ValueT into whatever's
// already pointed at" - see TypedProperty::set()'s own comment on why
// that distinction matters (it's what lets a future generic Reader pass
// Class::createInstance()'s own std::any straight through with no
// per-type unboxing).
TEST(ReflectionIO, PtrSetterPropertyReassignsWhichObjectIsPointedAt) {
    const Class* sprocketClass = RegisterAndGetSprocketClass();
    const Property* cogProp = sprocketClass->property("optionalCog");
    Sprocket s;
    Cog* freshCog = new Cog(7);

    cogProp->set(&s, std::any(freshCog));

    EXPECT_EQ(s.optionalCog(), freshCog);
    EXPECT_EQ(s.optionalCog()->teeth, 7);

    delete freshCog;
}

// ---------------------------------------------------------------------
// Getter/Setter (by value) and getter-only modes - neither ever backed
// by a real pointer-to-member, so isAddressable() is false and
// address() throws rather than returning a dangling pointer to a
// temporary.
// ---------------------------------------------------------------------

TEST(ReflectionIO, GetterSetterPropertyByValueRoundTrips) {
    const Class* sprocketClass = RegisterAndGetSprocketClass();
    const Property* labelProp = sprocketClass->property("label");
    Sprocket s;

    EXPECT_FALSE(labelProp->isAddressable());
    EXPECT_THROW(labelProp->address(&s), std::logic_error);

    EXPECT_EQ(labelProp->getAs<std::string>(&s), "default");

    labelProp->set(&s, std::any(std::string("renamed")));
    EXPECT_EQ(s.label(), "renamed");
    EXPECT_EQ(labelProp->getAs<std::string>(&s), "renamed");
}

// Getter-only: set() is a silent no-op (same contract a getter-only
// Property has always had - see TypedProperty::set()'s own comment on
// deliberately never improvising a "set" out of a bare getter), not an
// exception or a partial write.
TEST(ReflectionIO, GetterOnlyPropertyIsSilentlyReadOnly) {
    const Class* sprocketClass = RegisterAndGetSprocketClass();
    const Property* fixedIdProp = sprocketClass->property("fixedId");
    Sprocket s;

    EXPECT_FALSE(fixedIdProp->isAddressable());
    EXPECT_THROW(fixedIdProp->address(&s), std::logic_error);
    EXPECT_EQ(fixedIdProp->getAs<int>(&s), 42);

    fixedIdProp->set(&s, std::any(999));

    EXPECT_EQ(s.fixedId(), 42);
    EXPECT_EQ(fixedIdProp->getAs<int>(&s), 42);
}

// ---------------------------------------------------------------------
// propertyCollection() - the accessor-fn (CountFn/GetAtFn/AddFn/RemoveFn)
// mode, for a collection with no real, gettable/addressable ContainerT
// at all (see reflection2.cpp's "childViews" for the real-world case
// this mirrors). Never addressable; add()/remove() call the real
// methods directly - by construction here, since Sprocket exposes no
// container to mutate any other way, a passing test IS proof the real
// addCog()/removeCog() ran, not some incidental container swap.
// ---------------------------------------------------------------------

TEST(ReflectionIO, PropertyCollectionReportsAddRemoveNotAddressable) {
    const Class* sprocketClass = RegisterAndGetSprocketClass();
    const Property* cogsProp = sprocketClass->property("cogs");
    const auto* collection = dynamic_cast<const PropertyCollection*>(cogsProp);
    ASSERT_NE(collection, nullptr);

    EXPECT_TRUE(cogsProp->isCollection());
    EXPECT_FALSE(cogsProp->isAddressable());
    EXPECT_TRUE(collection->supportsAddRemove());
    EXPECT_TRUE(cogsProp->shouldCreateOnHeap());  // Cog* element - see flagsFor()'s own comment
}

TEST(ReflectionIO, PropertyCollectionAddDrivesTheRealMethod) {
    const Class* sprocketClass = RegisterAndGetSprocketClass();
    const auto* collection = dynamic_cast<const PropertyCollection*>(sprocketClass->property("cogs"));
    Sprocket s;
    Cog* cog1 = new Cog(3);
    Cog* cog2 = new Cog(5);

    collection->add(&s, std::any(cog1));
    collection->add(&s, std::any(cog2));

    ASSERT_EQ(s.cogCount(), 2u);
    EXPECT_EQ(s.cogAt(0), cog1);
    EXPECT_EQ(s.cogAt(1), cog2);

    // Whole-container get() synthesizes a snapshot from count()/getAt(),
    // not a real container - still enumerable through the exact same
    // PropertyCollection interface a MemberPtr-backed collection uses.
    std::any boxed = collection->get(&s);
    ASSERT_EQ(collection->count(boxed), 2u);
    EXPECT_EQ(std::any_cast<Cog*>(collection->get(boxed, 0)), cog1);
    EXPECT_EQ(std::any_cast<Cog*>(collection->get(boxed, 1)), cog2);

    collection->remove(&s, std::any(cog1));
    ASSERT_EQ(s.cogCount(), 1u);
    EXPECT_EQ(s.cogAt(0), cog2);

    delete cog1;
    delete cog2;
}

// ---------------------------------------------------------------------
// Class::createInstance() / TypedClass<T>::createInstanceTyped() - the
// registered default constructor, exercised directly (test_reflection.cpp
// covers property access but never actually builds a Sprocket/Gadget
// through reflection).
// ---------------------------------------------------------------------

TEST(ReflectionIO, CreateInstanceBuildsARealDefaultConstructedObject) {
    const Class* sprocketClass = RegisterAndGetSprocketClass();

    std::any created = sprocketClass->createInstance();
    ASSERT_TRUE(created.has_value());
    Sprocket* s = std::any_cast<Sprocket*>(created);
    ASSERT_NE(s, nullptr);

    EXPECT_EQ(s->label(), "default");
    EXPECT_EQ(s->fixedId(), 42);
    EXPECT_EQ(s->cogCount(), 0u);

    delete s;
}

TEST(ReflectionIO, TypedCreateInstanceTypedReturnsRealTypeDirectly) {
    RegisterAndGetSprocketClass();  // ensure Sprocket is registered before classinfo<Sprocket>() below
    const TypedClass<Sprocket>* sprocketClass = classinfo<Sprocket>();
    ASSERT_NE(sprocketClass, nullptr);

    Sprocket* s = sprocketClass->createInstanceTyped();
    ASSERT_NE(s, nullptr);
    EXPECT_EQ(s->label(), "default");

    delete s;
}

// ---------------------------------------------------------------------
// ClassWriter::enterInstance()/exitInstance()'s runtime cycle guard - see
// its own comment in reflection.h. Real, previously-reproduced bug this
// guards against: a self-referential addressable property (e.g.
// View::rootView() for a RootView instance, whose own constructor points
// it right back at itself - view.h) recursing through TypedClass<T>::
// write()/read() forever. Loop below is a minimal, deliberately-cyclic
// stand-in with the same shape as that real case - a *reference*-returning
// getter, no setter (RefGetter/addressable mode - see TypedProperty's own
// comment on its four backing modes) - self_ is always live and always
// addressable, so without the guard both write() and read() would never
// return.
//
// Deliberately not a pointer-returning getter (PtrGetter mode) instead:
// that mode always reports shouldCreateOnHeap() (TypedProperty's own
// ctor - a PtrGetter property is "always a fresh instance on read",
// regardless of what it currently points at, see TypedProperty::read()'s
// own comment), so a self-referential *pointer* getter recurses into
// Class::createInstance() building a genuinely new object every level
// instead of re-entering the same live one - the (clazz, instancePtr)
// guard can't catch that (each instancePtr really is different), and nothing
// here does either; that's a real, separate, currently-theoretical gap
// (no PtrGetter-mode getter in the real codebase is actually
// self-referential today - View::rootView() is exactly this shape, but
// stays ignore-annotated, see view.h - so it's never reached this way in
// practice) worth knowing about rather than fixing blind.
namespace {

class Loop {
public:
    Loop() : self_(this) {}

    Loop& self() { return *self_; }

private:
    Loop* self_;
};

const Class* RegisterAndGetLoopClass() {
    static const Class* registered = [] {
        ClassBuilder<Loop> builder;
        builder.clazz()
            .property("self", Scope::Public, &Loop::self)
            .constructor<>();
        ReflectionRegistry::registerClass(builder);
        return classinfo(typeid(Loop));
    }();
    return registered;
}

}  // namespace

TEST(ReflectionIO, WriteTerminatesOnASelfReferentialAddressableProperty) {
    RegisterAndGetLoopClass();
    Loop loop;

    ObjectWriter writer;
    writer.write(&loop);  // would stack-overflow without the enterInstance() guard

    std::string text = json5::to_string(writer.doc);
    // The top-level object itself is still written - only the cyclic
    // "self" property (pointing right back at the same, already-open Loop)
    // is skipped entirely, per ClassWriter::enterInstance()'s own
    // documented contract. json5::to_string() emits unquoted keys (e.g.
    // `type: "Loop"`), hence the trailing ":" instead of a closing quote.
    EXPECT_NE(text.find("type:"), std::string::npos);
    EXPECT_EQ(text.find("self:"), std::string::npos);
}

TEST(ReflectionIO, ReadTerminatesOnASelfReferentialAddressableProperty) {
    RegisterAndGetLoopClass();
    Loop written;

    ObjectWriter writer;
    writer.write(&written);

    ObjectReader reader;
    json5::error err = json5::from_string(json5::to_string(writer.doc), reader.doc);
    ASSERT_FALSE(err);

    Loop fresh;
    reader.read(&fresh);  // would stack-overflow without the enterInstance() guard

    EXPECT_EQ(&fresh.self(), &fresh);
}

namespace {

struct ProxiedReal {};

struct ProxyStandIn {};

const Class* RegisterProxyClasses() {
    static const Class* registered = [] {
        ClassBuilder<ProxyStandIn> standInBuilder;
        standInBuilder.clazz().proxyFor("ProxiedReal");
        ReflectionRegistry::registerClass(standInBuilder);

        ClassBuilder<ProxiedReal> realBuilder;
        realBuilder.clazz().proxy("ProxyStandIn");
        ReflectionRegistry::registerClass(realBuilder);

        return classinfo(typeid(ProxiedReal));
    }();
    return registered;
}

// A minimal type with a real, registered "setDesignTime" Method, standing
// in for newui::Component without this test file needing to depend on it -
// Class::trySetDesignTime() (reflection.h) looks the method up by name
// through the ordinary reflection API, same as Component::setDesignTime()
// itself already is (its own @reflect ignore=true only excludes it from
// Property-pairing, not Method registration - see component.h and the
// generated newui_reflection_generated.cpp, which already emits
// .method("setDesignTime", ...) for it).
struct DesignAwareThing {
    bool designTime = false;
    void setDesignTime(bool v) { designTime = v; }
};

const Class* RegisterDesignAwareThing() {
    static const Class* registered = [] {
        ClassBuilder<DesignAwareThing> builder;
        builder.clazz()
            .constructor<>()
            .method("setDesignTime", Scope::Public, &DesignAwareThing::setDesignTime);
        ReflectionRegistry::registerClass(builder);
        return classinfo(typeid(DesignAwareThing));
    }();
    return registered;
}

// Base/derived pair mirroring the real Component/View relationship -
// setDesignTime lives only on the base, never redeclared on the derived
// class, so trySetDesignTime() must walk parentClass() to find it.
struct DesignAwareBase {
    bool designTime = false;
    void setDesignTime(bool v) { designTime = v; }
};

struct DesignAwareDerived : DesignAwareBase {};

void RegisterDesignAwareBaseAndDerived() {
    static bool done = [] {
        ClassBuilder<DesignAwareBase> baseBuilder;
        baseBuilder.clazz()
            .constructor<>()
            .method("setDesignTime", Scope::Public, &DesignAwareBase::setDesignTime);
        ReflectionRegistry::registerClass(baseBuilder);

        ClassBuilder<DesignAwareDerived> derivedBuilder;
        derivedBuilder.clazz().constructor<>().base<DesignAwareBase>();
        ReflectionRegistry::registerClass(derivedBuilder);
        return true;
    }();
    (void)done;
}

}  // namespace

TEST(ReflectionIO, TrySetDesignTimeWalksParentClassToFindTheMethod) {
    RegisterDesignAwareBaseAndDerived();

    DesignAwareDerived instance;
    const Class* derivedClazz = classinfo(typeid(DesignAwareDerived));
    ASSERT_NE(derivedClazz, nullptr);

    // Class::method() itself now walks parentClass() (reflection.cpp), so
    // a method declared only on the base resolves through the derived
    // class too - confirming that here isn't just incidental, it's the
    // same lookup trySetDesignTime() below now relies on directly (no
    // separate parentClass() walk of its own any more - see its own
    // comment).
    ASSERT_NE(derivedClazz->method("setDesignTime"), nullptr);

    derivedClazz->trySetDesignTime(&instance, true);
    EXPECT_TRUE(instance.designTime);
}

TEST(ReflectionIO, DesignModeWriteSubstitutesProxyForRealClassName) {
    RegisterProxyClasses();
    ProxyStandIn instance;

    ObjectWriter writer;
    writer.setDesignMode(true);
    writer.write(&instance);

    std::string text = json5::to_string(writer.doc);
    EXPECT_NE(text.find("type: \"ProxiedReal\""), std::string::npos);
    EXPECT_EQ(text.find("ProxyStandIn"), std::string::npos);
}

TEST(ReflectionIO, NonDesignModeWriteKeepsTheProxysOwnClassName) {
    RegisterProxyClasses();
    ProxyStandIn instance;

    ObjectWriter writer;  // setDesignMode() never called - defaults to false
    writer.write(&instance);

    std::string text = json5::to_string(writer.doc);
    EXPECT_NE(text.find("type: \"ProxyStandIn\""), std::string::npos);
}

TEST(ReflectionIO, WriteWithNoProxyForIsUnaffectedByDesignMode) {
    RegisterDesignAwareThing();
    DesignAwareThing instance;

    ObjectWriter writer;
    writer.setDesignMode(true);
    writer.write(&instance);

    std::string text = json5::to_string(writer.doc);
    EXPECT_NE(text.find("type: \"DesignAwareThing\""), std::string::npos);
}

TEST(ReflectionIO, DesignModeReadNewPropagatesDesignTimeOntoFreshInstance) {
    const Class* clazz = RegisterDesignAwareThing();
    DesignAwareThing written;

    ObjectWriter writer;
    writer.write(&written);

    ObjectReader reader;
    json5::error err = json5::from_string(json5::to_string(writer.doc), reader.doc);
    ASSERT_FALSE(err);

    reader.setDesignMode(true);
    DesignAwareThing* fresh = reader.readNew<DesignAwareThing>();
    ASSERT_NE(fresh, nullptr);
    EXPECT_TRUE(fresh->designTime);
    delete fresh;
    (void)clazz;
}

TEST(ReflectionIO, NonDesignModeReadNewLeavesDesignTimeUnset) {
    RegisterDesignAwareThing();
    DesignAwareThing written;

    ObjectWriter writer;
    writer.write(&written);

    ObjectReader reader;
    json5::error err = json5::from_string(json5::to_string(writer.doc), reader.doc);
    ASSERT_FALSE(err);

    // setDesignMode() never called - defaults to false.
    DesignAwareThing* fresh = reader.readNew<DesignAwareThing>();
    ASSERT_NE(fresh, nullptr);
    EXPECT_FALSE(fresh->designTime);
    delete fresh;
}

// ---------------------------------------------------------------------
// Class::isStringValue() (ClassBuilder<T>::stringValue(), reflection.h) -
// Color is the one real class registered with it (see the "@reflect
// stringvalue" comment directly above `class Color`, color.h), so these
// exercise the real, generated newui::Color registration directly rather
// than a test-only stand-in, through ViewStyle::borderFill() - a genuine
// plain by-value getter/setter Color property (the "neither addressable
// nor heap" branch of TypedProperty<SourceT,ValueT>::read()/write(),
// reflection.h) - the exact shape a "borderFill: \"red\"" value in a real
// .newui file goes through.
// ---------------------------------------------------------------------

using newui::Color;
using newui::ViewStyle;

TEST(ColorStringValue, WriteEmitsACompactStringInsteadOfANestedObject) {
    ViewStyle style;
    style.setBorderFill(Color(1.0f, 0.0f, 0.0f, 1.0f));  // opaque red

    ObjectWriter writer;
    writer.write(&style);

    std::string text = json5::to_string(writer.doc);
    EXPECT_NE(text.find("borderFill: \"#ff0000ff\""), std::string::npos) << text;
    // The old nested-object form ("borderFill":{"type":"Color",...}) must
    // be gone, not merely coexisting alongside the new string form.
    EXPECT_EQ(text.find("borderFill: {"), std::string::npos) << text;
}

TEST(ColorStringValue, ReadAcceptsAHexStringForBorderFill) {
    ObjectReader reader;
    json5::error err = json5::from_string("{ borderFill: \"#00ff00ff\" }", reader.doc);
    ASSERT_FALSE(err);

    ViewStyle style;
    reader.read(&style);

    EXPECT_EQ(style.borderFill(), Color(0.0f, 1.0f, 0.0f, 1.0f));
}

TEST(ColorStringValue, ReadAcceptsACssNamedColorForBorderFill) {
    ObjectReader reader;
    json5::error err = json5::from_string("{ borderFill: \"red\" }", reader.doc);
    ASSERT_FALSE(err);

    ViewStyle style;
    reader.read(&style);

    EXPECT_EQ(style.borderFill(), Color::fromName("red"));
}

TEST(ColorStringValue, ReadAcceptsAUIColorRoleNameForBorderFill) {
    ObjectReader reader;
    json5::error err = json5::from_string("{ borderFill: \"WindowBackground\" }", reader.doc);
    ASSERT_FALSE(err);

    ViewStyle style;
    reader.read(&style);

    // Live-resolved, same as Color::fromString() itself would - not a
    // hardcoded expectation, since which actual RGB this is depends on the
    // test machine's current Light/Dark mode setting (UIColorManager).
    Color expected;
    ASSERT_TRUE(Color::fromUIColorRoleName("WindowBackground", expected));
    EXPECT_EQ(style.borderFill(), expected);
}

TEST(ColorStringValue, ReadStillAcceptsTheOldNestedObjectFormForBackwardCompatibility) {
    ObjectReader reader;
    json5::error err = json5::from_string(
        "{ borderFill: { type: \"Color\", r: 0, g: 1, b: 0, a: 1 } }", reader.doc);
    ASSERT_FALSE(err);

    ViewStyle style;
    reader.read(&style);

    EXPECT_EQ(style.borderFill(), Color(0.0f, 1.0f, 0.0f, 1.0f));
}

TEST(ColorStringValue, WriteThenReadRoundTripsExactly) {
    ViewStyle written;
    // Starts from an already hex-quantized string (not an arbitrary float
    // triple) so the round trip is exact - Color::toString() always
    // quantizes to 8 bits/channel, so e.g. Color(0.25f, ...) wouldn't
    // compare == after going through it, purely from that lossy
    // float<->byte conversion, nothing to do with this test's own subject.
    written.setBorderFill(Color(std::string("#4080c0ff")));

    ObjectWriter writer;
    writer.write(&written);

    ObjectReader reader;
    json5::error err = json5::from_string(json5::to_string(writer.doc), reader.doc);
    ASSERT_FALSE(err);

    ViewStyle fresh;
    reader.read(&fresh);

    EXPECT_EQ(fresh.borderFill(), written.borderFill());
}

// View::isLayoutIgnored()/setLayoutIgnored() are paired by reflectgen into the real "layoutIgnored"
// property, so a saved document (and the designer) can carry it.
TEST(ReflectionIO, ViewLayoutIgnoredIsARealPropertyThatRoundTripsAndDefaultsToFalse) {
    auto* view = new newui::SubView();
    view->setLayoutIgnored(true);

    ObjectWriter writer;
    writer.write(view);
    const std::string text = json5::to_string(writer.doc);
    EXPECT_NE(text.find("layoutIgnored: true"), std::string::npos) << text;

    ObjectReader reader;
    ASSERT_FALSE(json5::from_string(text, reader.doc));
    newui::View* fresh = reader.readNew<newui::View>();
    ASSERT_NE(fresh, nullptr);
    EXPECT_TRUE(fresh->isLayoutIgnored());

    // Omitting the key leaves the default: an existing saved document is unaffected.
    ObjectReader plain;
    ASSERT_FALSE(json5::from_string("{ type: \"SubView\" }", plain.doc));
    newui::View* defaulted = plain.readNew<newui::View>();
    ASSERT_NE(defaulted, nullptr);
    EXPECT_FALSE(defaulted->isLayoutIgnored());

    for (newui::View* v : { fresh, defaulted, static_cast<newui::View*>(view) }) {
        v->destroy();
        delete v;
    }
}

// DropDownList::selectedIndex() is a std::optional<std::size_t>: a layout file has to be able to set it.
TEST(ReflectionIO, DropDownListSelectedIndexRoundTripsAndDefaultsToNone) {
    ObjectReader reader;
    ASSERT_FALSE(json5::from_string(
        "{ type: \"DropDownList\", model: { type: \"StringListModel\", items: [\"a\", \"b\", \"c\"] }, selectedIndex: 2 }",
        reader.doc));
    auto* loaded = dynamic_cast<newui::DropDownList*>(reader.readNew<newui::View>());
    ASSERT_NE(loaded, nullptr);
    EXPECT_EQ(loaded->selectedIndex(), std::optional<std::size_t>(2));

    ObjectWriter writer;
    writer.write(loaded);
    const std::string text = json5::to_string(writer.doc);
    EXPECT_NE(text.find("selectedIndex: 2"), std::string::npos) << text;

    // Nothing selected writes no key, and no key reads back as nothing selected.
    loaded->setSelectedIndex(std::nullopt);
    ObjectWriter none;
    none.write(loaded);
    const std::string noneText = json5::to_string(none.doc);
    EXPECT_EQ(noneText.find("selectedIndex"), std::string::npos) << noneText;

    ObjectReader again;
    ASSERT_FALSE(json5::from_string(noneText, again.doc));
    auto* reloaded = dynamic_cast<newui::DropDownList*>(again.readNew<newui::View>());
    ASSERT_NE(reloaded, nullptr);
    EXPECT_FALSE(reloaded->selectedIndex().has_value());

    for (newui::View* v : { static_cast<newui::View*>(loaded), static_cast<newui::View*>(reloaded) }) {
        v->destroy();
        delete v;
    }
}

// ---------------------------------------------------------------------
// Integer properties are matched by exact type (reflection.cpp), because
// std::size_t / std::uint64_t / long map to different built-in types on
// Windows and Apple. Every integer type must round-trip through
// ObjectWriter/ObjectReader (values stay inside int32 range: ClassReader
// only has a 32-bit readInt()).
// ---------------------------------------------------------------------
namespace {

struct IntegerBag {
    std::size_t sizeValue = 0;
    std::uint64_t u64Value = 0;
    std::int64_t i64Value = 0;
    long longValue = 0;
    unsigned long ulongValue = 0;
    long long llValue = 0;
    unsigned long long ullValue = 0;
    std::int16_t i16Value = 0;
    std::uint8_t u8Value = 0;
    int intValue = 0;
    unsigned int uintValue = 0;
};

const Class* RegisterAndGetIntegerBagClass() {
    static const Class* registered = [] {
        ClassBuilder<IntegerBag> builder;
        builder.clazz()
            .field("sizeValue", Scope::Public, &IntegerBag::sizeValue)
            .field("u64Value", Scope::Public, &IntegerBag::u64Value)
            .field("i64Value", Scope::Public, &IntegerBag::i64Value)
            .field("longValue", Scope::Public, &IntegerBag::longValue)
            .field("ulongValue", Scope::Public, &IntegerBag::ulongValue)
            .field("llValue", Scope::Public, &IntegerBag::llValue)
            .field("ullValue", Scope::Public, &IntegerBag::ullValue)
            .field("i16Value", Scope::Public, &IntegerBag::i16Value)
            .field("u8Value", Scope::Public, &IntegerBag::u8Value)
            .field("intValue", Scope::Public, &IntegerBag::intValue)
            .field("uintValue", Scope::Public, &IntegerBag::uintValue)
            .constructor<>();
        ReflectionRegistry::registerClass(builder);
        return classinfo(typeid(IntegerBag));
    }();
    return registered;
}

}  // namespace

TEST(ReflectionIO, EveryIntegerTypeRoundTripsThroughObjectWriterAndReader) {
    RegisterAndGetIntegerBagClass();

    IntegerBag written;
    written.sizeValue = 123456;
    written.u64Value = 2000000000ull;
    written.i64Value = -2000000000ll;
    written.longValue = -77777;
    written.ulongValue = 88888;
    written.llValue = -99999;
    written.ullValue = 111111;
    written.i16Value = -1234;
    written.u8Value = 200;
    written.intValue = -42;
    written.uintValue = 4242;

    ObjectWriter writer;
    writer.write(&written);

    ObjectReader reader;
    json5::error err = json5::from_string(json5::to_string(writer.doc), reader.doc);
    ASSERT_FALSE(err);

    IntegerBag fresh;
    reader.read(&fresh);

    EXPECT_EQ(fresh.sizeValue, written.sizeValue);
    EXPECT_EQ(fresh.u64Value, written.u64Value);
    EXPECT_EQ(fresh.i64Value, written.i64Value);
    EXPECT_EQ(fresh.longValue, written.longValue);
    EXPECT_EQ(fresh.ulongValue, written.ulongValue);
    EXPECT_EQ(fresh.llValue, written.llValue);
    EXPECT_EQ(fresh.ullValue, written.ullValue);
    EXPECT_EQ(fresh.i16Value, written.i16Value);
    EXPECT_EQ(fresh.u8Value, written.u8Value);
    EXPECT_EQ(fresh.intValue, written.intValue);
    EXPECT_EQ(fresh.uintValue, written.uintValue);
}
