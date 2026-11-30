/* crates/gpui's PathBuilder: the segments it records, the bounds it reports,
 * and the SVG arc it turns into circles and ellipses. A backend path needs a
 * paint context, so the numbers are what a test can read here. */

#include "Test.h"

void TestPathBuilder() {
    TestSuite("path_builder");
    Arena* a = ArenaNew();

    // A square, closed: four points and a close.
    PathBuilder* square = PathBuilderNew(a);
    PathBuilderMoveTo(square, Point{0, 0});
    PathBuilderLineTo(square, Point{40, 0});
    PathBuilderLineTo(square, Point{40, 40});
    PathBuilderLineTo(square, Point{0, 40});
    PathBuilderClose(square);
    utassert(PathBuilderSegments(square) == 5);
    Bounds box = PathBuilderBounds(square);
    utassert(box.x == 0 && box.y == 0 && box.w == 40 && box.h == 40);

    // A polygon adds its first point as a move and one line per later point.
    PathBuilder* poly = PathBuilderNew(a);
    Point points[3] = {{10, 10}, {20, 30}, {30, 10}};
    PathBuilderAddPolygon(poly, points, 3, true);
    utassert(PathBuilderSegments(poly) == 4);

    // A half circle: from (r, 0) to (-r, 0) with equal radii. The box is the
    // whole circle's, because an arc's extent is reported as its centre plus
    // its radius — a caller only needs a box to paint a gradient across.
    PathBuilder* arc = PathBuilderNew(a);
    PathBuilderMoveTo(arc, Point{50, 50});
    PathBuilderArcTo(arc, Point{50, 50}, 0, false, true, Point{-50, 50});
    Bounds arcBox = PathBuilderBounds(arc);
    utassert(arcBox.w > 99.f && arcBox.w < 101.f);
    utassert(arcBox.h > 99.f && arcBox.h < 101.f);

    // An ellipse with unequal radii takes the cubic approximation, so its box
    // is the swept half rather than the whole ellipse: the curves say exactly
    // where it went.
    PathBuilder* ellipse = PathBuilderNew(a);
    PathBuilderMoveTo(ellipse, Point{60, 0});
    PathBuilderArcTo(ellipse, Point{60, 30}, 0, false, true, Point{-60, 0});
    Bounds eBox = PathBuilderBounds(ellipse);
    utassert(eBox.w > 119.f && eBox.w < 121.f);
    // The cubic control points sit just outside the curve, so the box is a
    // little taller than the ellipse itself.
    utassert(eBox.h > 29.f && eBox.h < 33.f);

    // Translate and scale move what was already recorded.
    PathBuilder* moved = PathBuilderNew(a);
    PathBuilderMoveTo(moved, Point{0, 0});
    PathBuilderLineTo(moved, Point{10, 10});
    PathBuilderTranslate(moved, Point{5, 5});
    PathBuilderScale(moved, 2);
    Bounds mBox = PathBuilderBounds(moved);
    utassert(mBox.x == 10 && mBox.y == 10 && mBox.w == 20 && mBox.h == 20);

    ArenaDelete(a);
}
