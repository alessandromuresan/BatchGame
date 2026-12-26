#include <doctest/doctest.h>

#include <algorithm>
#include <memory>
#include <span>
#include <string>

#include "bg/fixed_vector.hpp"

using bg::FixedVector;

TEST_CASE("fixed vector: grows to its capacity and no further") {
    FixedVector<int, 3> v;
    CHECK(v.empty());
    for (int i = 0; i < 3; i++) v.push_back(i);
    CHECK(v.full());
    CHECK_THROWS_AS(v.push_back(3), bg::AssertionFailed);
    CHECK_THROWS_AS(v.resize(4), bg::AssertionFailed);
    CHECK((v == FixedVector<int, 3>{0, 1, 2}));
    v.clear();
    CHECK_THROWS_AS(v.pop_back(), bg::AssertionFailed);
}

TEST_CASE("fixed vector: erase keeps the order, and works with remove_if") {
    using Strings = FixedVector<std::string, 8>;
    Strings v{"a", "b", "c", "d", "e"};
    CHECK(*v.erase(v.begin() + 1) == "c");
    CHECK((v == Strings{"a", "c", "d", "e"}));
    v.erase(std::remove_if(v.begin(), v.end(), [](const std::string& s) { return s == "a" || s == "d"; }), v.end());
    CHECK((v == Strings{"c", "e"}));
    CHECK((v.erase(v.end(), v.end()) == v.end()));
    CHECK((v.erase(v.begin(), v.end()) == v.end()));
    CHECK(v.empty());
}

TEST_CASE("fixed vector: copies, moves, and destroys every element exactly once") {
    using Pointers = FixedVector<std::shared_ptr<int>, 4>;
    const auto counter = std::make_shared<int>(0);
    {
        Pointers a;
        a.assign(3, counter);
        CHECK(counter.use_count() == 4);
        Pointers b = a;
        CHECK(counter.use_count() == 7);
        b = std::move(a);
        CHECK(b.size() == 3);
        CHECK(counter.use_count() == 4);
        const Pointers& self = b;
        b = self;
        CHECK(counter.use_count() == 4);
        b.resize(1);
        CHECK(counter.use_count() == 2);
        b.resize(2);
        CHECK(b[1].get() == nullptr);
    }
    CHECK(counter.use_count() == 1);
}

TEST_CASE("fixed vector: converts to a span") {
    const FixedVector<int, 4> v{1, 2, 3};
    const std::span<const int> s = v;
    CHECK(s.size() == 3);
    CHECK(s[2] == 3);
}
