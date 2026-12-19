#include "../Inkeys/Inkeys/Drawing/Draw3/WhiteboardPro/WhiteboardPro.Classroom.h"
#include "../Inkeys/Inkeys/Drawing/Draw3/WhiteboardPro/WhiteboardPro.SubjectTools.h"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <set>
#include <string>
#include <vector>

namespace
{
	using namespace Inkeys::WhiteboardPro;

	int g_failures = 0;

	void Check(bool cond, const char* expr, int line)
	{
		if (!cond)
		{
			std::cerr << "[FAIL] line " << line << ": " << expr << "\n";
			++g_failures;
		}
	}

	void CheckNear(double actual, double expected, double eps, const char* name, int line)
	{
		if (std::fabs(actual - expected) > eps)
		{
			std::cerr << "[FAIL] line " << line << ": " << name
				<< " actual=" << actual << " expected=" << expected
				<< " eps=" << eps << "\n";
			++g_failures;
		}
	}

#define WB_CHECK(cond) Check((cond), #cond, __LINE__)
#define WB_NEAR(a, b, eps) CheckNear(static_cast<double>(a), static_cast<double>(b), static_cast<double>(eps), #a, __LINE__)

	void TestRuler()
	{
		WbRuler ruler;
		ruler.visible = true;
		ruler.origin = { 100.0f, 200.0f };
		ruler.angleRad = 0.0f;
		ruler.SetLength(400.0f);
		ruler.SetScale(40.0f); // 10 cm ruler, 4 px per mm

		WB_CHECK(ruler.ContainsPoint({ 250.0f, 230.0f }));
		WB_CHECK(!ruler.ContainsPoint({ 250.0f, 150.0f }));

		const auto ticks = ruler.GenerateTicks(true);
		// 0..100 mm = 101 ticks on each edge
		WB_CHECK(ticks.size() == 202);
		int majorCount = 0;
		for (const auto& t : ticks)
		{
			if (t.major && !t.label.empty()) ++majorCount;
		}
		WB_CHECK(majorCount == 11); // 0..10

		// Snap to top and bottom edges
		const auto topSnap = ruler.SnapPointToEdge({ 250.0f, 190.0f }, 22.0f);
		WB_CHECK(topSnap.snapped);
		WB_CHECK(topSnap.edgeIndex == 0);
		WB_NEAR(topSnap.point.x, 250.0f, 1e-3);
		WB_NEAR(topSnap.point.y, 200.0f, 1e-3);

		const auto botSnap = ruler.SnapPointToEdge({ 250.0f, 200.0f + ruler.thicknessPx + 8.0f }, 22.0f);
		WB_CHECK(botSnap.snapped);
		WB_CHECK(botSnap.edgeIndex == 1);
		WB_NEAR(botSnap.point.y, 200.0f + ruler.thicknessPx, 1e-3);

		const auto missSnap = ruler.SnapPointToEdge({ 250.0f, 120.0f }, 22.0f);
		WB_CHECK(!missSnap.snapped);

		// Rotate around center preserves center
		const WbVec2 oldCenter = ruler.Center();
		ruler.RotateAroundCenter(static_cast<float>(kWbPi / 4.0));
		const WbVec2 newCenter = ruler.Center();
		WB_NEAR(newCenter.x, oldCenter.x, 1e-2);
		WB_NEAR(newCenter.y, oldCenter.y, 1e-2);

		const WbVec2 worldEdgePt = ruler.LocalToWorld({ 120.0f, 0.0f });
		const WbVec2 outsidePt = worldEdgePt - ruler.Normal() * 10.0f;
		const auto rotSnap = ruler.SnapPointToEdge(outsidePt, 20.0f);
		WB_CHECK(rotSnap.snapped);
		WB_NEAR(rotSnap.point.x, worldEdgePt.x, 1e-2);
		WB_NEAR(rotSnap.point.y, worldEdgePt.y, 1e-2);
	}

	void TestSetSquare()
	{
		WbSetSquare sq;
		sq.kind = WbSetSquareKind::Deg45_45_90;
		sq.origin = { 100.0f, 400.0f };
		sq.SetLegLength(200.0f);
		const auto ang45 = sq.AngleDegreesAtVertices();
		WB_NEAR(ang45[0], 90.0f, 1e-3);
		WB_NEAR(ang45[1], 45.0f, 1e-3);
		WB_NEAR(ang45[2], 45.0f, 1e-3);
		WB_CHECK(sq.ContainsPoint({ 140.0f, 360.0f }));
		WB_CHECK(!sq.ContainsPoint({ 280.0f, 220.0f }));

		// Verify uniform cutout distance to all 3 edges including hypotenuse
		const auto v = sq.Vertices();
		const auto inner = sq.InnerCutoutVertices();
		const float dEdge0 = ComputePointToSegmentDistance(inner[1], v[0], v[1]);
		const float dHyp = ComputePointToSegmentDistance(inner[1], v[1], v[2]);
		WB_NEAR(dEdge0, sq.cutoutMarginPx, 0.5);
		WB_NEAR(dHyp, sq.cutoutMarginPx, 0.5);

		// Snap along hypotenuse (edge 1)
		const WbVec2 hypMid = (v[1] + v[2]) * 0.5f;
		const auto snapHyp = sq.SnapPointToEdge(hypMid + WbVec2{ 8.0f, -8.0f }, 22.0f);
		WB_CHECK(snapHyp.snapped);
		WB_CHECK(snapHyp.edgeIndex == 1);
		WB_NEAR(snapHyp.point.x, hypMid.x, 0.5);
		WB_NEAR(snapHyp.point.y, hypMid.y, 0.5);

		// 30-60-90 triangle check
		sq.ToggleKind();
		WB_CHECK(sq.kind == WbSetSquareKind::Deg30_60_90);
		const auto v30 = sq.Vertices();
		const float legX = WbVec2::Distance(v30[0], v30[1]);
		const float legY = WbVec2::Distance(v30[0], v30[2]);
		WB_NEAR(std::atan2(legY, legX) * 180.0 / kWbPi, 30.0, 0.05);
		const auto ticks = sq.GenerateTicks();
		WB_CHECK(!ticks.empty());
		const WbVec2 oldC = sq.Center();
		sq.RotateAroundCenter(static_cast<float>(kWbPi / 3.0));
		WB_NEAR(sq.Center().x, oldC.x, 1e-2);
		WB_NEAR(sq.Center().y, oldC.y, 1e-2);
	}

	void TestProtractorAndCompass()
	{
		WbProtractor p;
		p.center = { 300.0f, 300.0f };
		p.SetRadius(160.0f);
		const auto ticks = p.GenerateDegreeTicks();
		WB_CHECK(ticks.size() == 181);
		WB_CHECK(ticks.front().label == "0");
		WB_CHECK(ticks[90].label == "90");
		WB_CHECK(ticks.back().label == "180");
		WB_CHECK(p.ContainsPoint({ 300.0f, 200.0f }));
		WB_CHECK(!p.ContainsPoint({ 300.0f, 380.0f }));

		// Acute / right / obtuse / straight / reflex
		const auto acute = WbProtractor::MeasureTwoRays({ 0, 0 }, { 100, 0 }, { 50, -50 });
		WB_NEAR(acute.acuteOrObtuseDeg, 45.0f, 0.1);
		WB_CHECK(acute.classification == WbAngleClassification::Acute);

		const auto right = WbProtractor::MeasureTwoRays({ 0, 0 }, { 100, 0 }, { 0, -100 });
		WB_NEAR(right.acuteOrObtuseDeg, 90.0f, 0.1);
		WB_CHECK(right.classification == WbAngleClassification::Right);

		const auto obtuse = WbProtractor::MeasureTwoRays({ 0, 0 }, { 100, 0 }, { -100, -100 });
		WB_NEAR(obtuse.acuteOrObtuseDeg, 135.0f, 0.1);
		WB_CHECK(obtuse.classification == WbAngleClassification::Obtuse);

		const auto straight = WbProtractor::MeasureTwoRays({ 0, 0 }, { 100, 0 }, { -100, 0 });
		WB_NEAR(straight.acuteOrObtuseDeg, 180.0f, 0.1);
		WB_CHECK(straight.classification == WbAngleClassification::Straight);

		const auto reflex = WbProtractor::MeasureTwoRays({ 0, 0 }, { 100, 0 }, { 0, 100 });
		WB_NEAR(reflex.reflexDeg, 270.0f, 0.1);
		WB_NEAR(reflex.acuteOrObtuseDeg, 90.0f, 0.1);
		WB_CHECK(reflex.classification == WbAngleClassification::Reflex);

		// Ray setters on protractor
		p.SetRayAToWorldPoint({ 460.0f, 300.0f });
		p.SetRayBToWorldPoint({ 300.0f, 140.0f });
		WB_NEAR(p.MeasureCurrentRays().acuteOrObtuseDeg, 90.0f, 0.1);

		// Compass
		WbCompass c;
		c.SetPivot({ 100.0f, 100.0f });
		c.SetStylusFromPoint({ 220.0f, 100.0f });
		WB_NEAR(c.radiusPx, 120.0f, 1e-3);
		WB_CHECK(c.HitTestPivot({ 105.0f, 96.0f }));
		WB_CHECK(c.HitTestStylus({ 218.0f, 104.0f }));

		const auto arc = c.GenerateArcFromAngles(0.0f, static_cast<float>(kWbPi * 0.5), 16);
		WB_CHECK(arc.size() == 17);
		for (const auto& pt : arc)
		{
			WB_NEAR(WbVec2::Distance(pt, c.pivot), 120.0f, 1e-2);
		}
		const auto circle = c.GenerateFullCircle(36);
		WB_CHECK(circle.size() == 37);
		WB_NEAR(circle.front().x, circle.back().x, 1e-3);
		WB_NEAR(circle.front().y, circle.back().y, 1e-3);
	}

	void TestFunctionPlotter()
	{
		const WbRect rect{ 0.0f, 0.0f, 400.0f, 300.0f };

		// Direct evaluation sanity checks
		WB_NEAR(EvaluateFunction(WbFunctionKind::Linear, 2.0, 3.0, -1.0, 0.0).y, 5.0, 1e-6);
		WB_NEAR(EvaluateFunction(WbFunctionKind::Quadratic, 2.0, 1.0, -2.0, 3.0).y, 3.0, 1e-6);
		WB_NEAR(EvaluateFunction(WbFunctionKind::Cubic, 2.0, 1.0, 1.0, 1.0).y, 14.0, 1e-6);
		WB_NEAR(EvaluateFunction(WbFunctionKind::Sine, kWbPi / 2.0, 2.0, 1.0, 0.0).y, 2.0, 1e-6);
		WB_NEAR(EvaluateFunction(WbFunctionKind::Cosine, 0.0, 3.0, 1.0, 0.0).y, 3.0, 1e-6);
		WB_CHECK(!EvaluateFunction(WbFunctionKind::Tangent, kWbPi / 2.0, 1.0, 1.0, 0.0).valid);
		WB_CHECK(!EvaluateFunction(WbFunctionKind::Reciprocal, 0.0, 1.0, 0.0, 0.0).valid);
		WB_NEAR(EvaluateFunction(WbFunctionKind::Exponential, 1.0, 2.0, 1.0, 0.0).y, 2.0 * std::exp(1.0), 1e-5);
		WB_CHECK(!EvaluateFunction(WbFunctionKind::Logarithm, 0.0, 1.0, 0.0, 0.0).valid);
		WB_CHECK(!EvaluateFunction(WbFunctionKind::Logarithm, -2.0, 1.0, 0.0, 0.0).valid);
		WB_NEAR(EvaluateFunction(WbFunctionKind::Logarithm, std::exp(1.0), 1.0, 0.0, 0.0).y, 1.0, 1e-6);

		// Continuous plots produce 1 segment
		for (WbFunctionKind fk : {
			WbFunctionKind::Linear, WbFunctionKind::Quadratic, WbFunctionKind::Cubic,
			WbFunctionKind::Sine, WbFunctionKind::Cosine, WbFunctionKind::Exponential })
		{
			WbFunctionPlotParams p;
			p.kind = fk;
			p.a = 1.0;
			p.b = (fk == WbFunctionKind::Sine || fk == WbFunctionKind::Cosine || fk == WbFunctionKind::Exponential) ? 1.0 : 0.0;
			p.domainMin = -3.0;
			p.domainMax = 3.0;
			p.rangeMin = -30.0;
			p.rangeMax = 30.0;
			const auto res = PlotFunction(p, rect);
			WB_CHECK(!res.segments.empty());
			WB_CHECK(res.segments.front().points.size() >= 10);
			WB_CHECK(!res.formulaLabel.empty());
		}

		// Tangent splits across vertical asymptotes (-pi/2 and +pi/2 inside [-4, 4])
		{
			WbFunctionPlotParams p;
			p.kind = WbFunctionKind::Tangent;
			p.a = 1.0;
			p.b = 1.0;
			p.c = 0.0;
			p.domainMin = -4.0;
			p.domainMax = 4.0;
			p.rangeMin = -6.0;
			p.rangeMax = 6.0;
			p.samples = 600;
			const auto res = PlotFunction(p, rect);
			WB_CHECK(res.segments.size() >= 3);
		}

		// Reciprocal splits at x = 0 even with odd sample count skipping 0
		{
			WbFunctionPlotParams p;
			p.kind = WbFunctionKind::Reciprocal;
			p.a = 1.0;
			p.b = 0.0;
			p.c = 0.0;
			p.domainMin = -5.0;
			p.domainMax = 5.0;
			p.rangeMin = -5.0;
			p.rangeMax = 5.0;
			p.samples = 199;
			const auto res = PlotFunction(p, rect);
			WB_CHECK(res.segments.size() == 2);
		}

		// Logarithm only plots x > 0
		{
			WbFunctionPlotParams p;
			p.kind = WbFunctionKind::Logarithm;
			p.a = 1.0;
			p.b = 0.0;
			p.c = 0.0;
			p.domainMin = -5.0;
			p.domainMax = 5.0;
			p.rangeMin = -5.0;
			p.rangeMax = 5.0;
			const auto res = PlotFunction(p, rect);
			WB_CHECK(res.segments.size() == 1);
			for (const auto& pt : res.segments.front().points)
			{
				WB_CHECK(pt.x > 200.0f); // x > 0 corresponds to right half of [0, 400]
			}
		}

		// WbShapeData helper
		WbShapeData s;
		s.functionKind = WbFunctionKind::Quadratic;
		s.fnA = 0.5f;
		s.fnB = 0.0f;
		s.fnC = -1.0f;
		const auto sr = PlotFunctionInRect(s, rect);
		WB_CHECK(!sr.segments.empty());
	}

	void TestSolids3D()
	{
		const WbRect rect{ 100.0f, 100.0f, 300.0f, 300.0f };
		const WbShapeKind solids[] = {
			WbShapeKind::SolidCube,
			WbShapeKind::SolidCuboid,
			WbShapeKind::SolidCylinder,
			WbShapeKind::SolidCone,
			WbShapeKind::SolidPyramid,
			WbShapeKind::SolidPrism,
			WbShapeKind::SolidSphere
		};
		for (WbShapeKind kind : solids)
		{
			WB_CHECK(IsSolidShape(kind));
			const auto mesh = BuildSolidMesh(kind, 5);
			WB_CHECK(!mesh.vertices.empty());
			WB_CHECK(!mesh.edges.empty());

			const auto ortho = ProjectSolid(kind, rect, 0.5f, 0.35f, 0.0f, false, 5, true);
			const auto persp = ProjectSolid(kind, rect, 0.5f, 0.35f, 0.0f, true, 5, true);
			WB_CHECK(!ortho.edges.empty());
			WB_CHECK(!persp.edges.empty());
			int hiddenCount = 0;
			int visibleCount = 0;
			for (const auto& e : persp.edges)
			{
				if (e.hidden) ++hiddenCount;
				else ++visibleCount;
			}
			WB_CHECK(visibleCount > 0);
			WB_CHECK(hiddenCount > 0); // Back-face / hidden edges must be classified!
		}
		WB_CHECK(!IsSolidShape(WbShapeKind::Rect));

		// Rotation changes projected positions
		const auto a = ProjectSolid(WbShapeKind::SolidCube, rect, 0.2f, 0.2f, 0.0f, true);
		const auto b = ProjectSolid(WbShapeKind::SolidCube, rect, 1.0f, 0.4f, 0.2f, true);
		WB_CHECK(WbVec2::Distance(a.vertices2D[0], b.vertices2D[0]) > 1.0f);
	}

	void TestSmartPenRecognizer()
	{
		// Line
		{
			std::vector<WbVec2> pts;
			for (int i = 0; i <= 20; ++i)
			{
				pts.push_back({ 20.0f + static_cast<float>(i) * 10.0f, 50.0f + static_cast<float>(i) * 3.0f });
			}
			const auto r = RecognizeSmartStroke(pts);
			WB_CHECK(r.kind == WbRecognizedShapeKind::Line);
		}

		// Arrow (single barb)
		{
			std::vector<WbVec2> pts;
			for (int i = 0; i <= 15; ++i) pts.push_back({ static_cast<float>(i) * 15.0f, 100.0f });
			for (int i = 1; i <= 5; ++i) pts.push_back({ 225.0f - static_cast<float>(i) * 8.0f, 100.0f - static_cast<float>(i) * 6.0f });
			const auto r = RecognizeSmartStroke(pts);
			WB_CHECK(r.kind == WbRecognizedShapeKind::Arrow);
		}

		// Arrow (double barb continuous)
		{
			std::vector<WbVec2> pts;
			for (int i = 0; i <= 15; ++i) pts.push_back({ static_cast<float>(i) * 15.0f, 100.0f });
			pts.push_back({ 190.0f, 75.0f });
			pts.push_back({ 225.0f, 100.0f });
			pts.push_back({ 190.0f, 125.0f });
			const auto r = RecognizeSmartStroke(pts);
			WB_CHECK(r.kind == WbRecognizedShapeKind::Arrow);
		}

		// Circle
		{
			std::vector<WbVec2> pts;
			for (int i = 0; i <= 48; ++i)
			{
				const float a = static_cast<float>(kWbPi * 2.0 * i / 48.0);
				pts.push_back({ 200.0f + std::cos(a) * 80.0f, 200.0f + std::sin(a) * 80.0f });
			}
			const auto r = RecognizeSmartStroke(pts);
			WB_CHECK(r.kind == WbRecognizedShapeKind::Circle);
		}

		// Ellipse
		{
			std::vector<WbVec2> pts;
			for (int i = 0; i <= 48; ++i)
			{
				const float a = static_cast<float>(kWbPi * 2.0 * i / 48.0);
				pts.push_back({ 200.0f + std::cos(a) * 120.0f, 200.0f + std::sin(a) * 55.0f });
			}
			const auto r = RecognizeSmartStroke(pts);
			WB_CHECK(r.kind == WbRecognizedShapeKind::Ellipse);
		}

		// Triangle
		{
			auto pushEdge = [](std::vector<WbVec2>& out, WbVec2 a, WbVec2 b, int steps)
			{
				for (int i = 0; i < steps; ++i)
				{
					const float t = static_cast<float>(i) / static_cast<float>(steps);
					out.push_back(a + (b - a) * t);
				}
			};
			std::vector<WbVec2> pts;
			pushEdge(pts, { 150.0f, 40.0f }, { 260.0f, 200.0f }, 12);
			pushEdge(pts, { 260.0f, 200.0f }, { 40.0f, 200.0f }, 12);
			pushEdge(pts, { 40.0f, 200.0f }, { 150.0f, 40.0f }, 12);
			pts.push_back(pts.front());
			const auto r = RecognizeSmartStroke(pts);
			WB_CHECK(r.kind == WbRecognizedShapeKind::Triangle);
		}

		// Rect
		{
			auto pushEdge = [](std::vector<WbVec2>& out, WbVec2 a, WbVec2 b, int steps)
			{
				for (int i = 0; i < steps; ++i)
				{
					const float t = static_cast<float>(i) / static_cast<float>(steps);
					out.push_back(a + (b - a) * t);
				}
			};
			std::vector<WbVec2> pts;
			pushEdge(pts, { 50.0f, 50.0f }, { 250.0f, 50.0f }, 12);
			pushEdge(pts, { 250.0f, 50.0f }, { 250.0f, 180.0f }, 10);
			pushEdge(pts, { 250.0f, 180.0f }, { 50.0f, 180.0f }, 12);
			pushEdge(pts, { 50.0f, 180.0f }, { 50.0f, 50.0f }, 10);
			pts.push_back(pts.front());
			const auto r = RecognizeSmartStroke(pts);
			WB_CHECK(r.kind == WbRecognizedShapeKind::Rect);
		}

		// Diamond
		{
			auto pushEdge = [](std::vector<WbVec2>& out, WbVec2 a, WbVec2 b, int steps)
			{
				for (int i = 0; i < steps; ++i)
				{
					const float t = static_cast<float>(i) / static_cast<float>(steps);
					out.push_back(a + (b - a) * t);
				}
			};
			std::vector<WbVec2> pts;
			pushEdge(pts, { 150.0f, 40.0f }, { 270.0f, 120.0f }, 12);
			pushEdge(pts, { 270.0f, 120.0f }, { 150.0f, 200.0f }, 12);
			pushEdge(pts, { 150.0f, 200.0f }, { 30.0f, 120.0f }, 12);
			pushEdge(pts, { 30.0f, 120.0f }, { 150.0f, 40.0f }, 12);
			pts.push_back(pts.front());
			const auto r = RecognizeSmartStroke(pts);
			WB_CHECK(r.kind == WbRecognizedShapeKind::Diamond);
		}

		// Degenerate / tiny stroke -> None
		WB_CHECK(RecognizeSmartStroke({ { 0, 0 }, { 2, 2 } }).kind == WbRecognizedShapeKind::None);
	}

	void TestOverlays()
	{
		// Curtain
		const WbRect canvas{ 0.0f, 0.0f, 1000.0f, 600.0f };
		WbCurtain curtain;
		curtain.Reset();
		WB_CHECK(curtain.active);
		WB_CHECK(curtain.ApertureRect(canvas).Empty());
		WB_CHECK(curtain.CoveredRects(canvas).size() == 1);
		curtain.Open();
		curtain.SetEdgeInset(WbCurtainEdge::Top, 0.2f);
		curtain.SetEdgeInset(WbCurtainEdge::Bottom, 0.1f);
		curtain.SetEdgeInset(WbCurtainEdge::Left, 0.15f);
		curtain.SetEdgeInset(WbCurtainEdge::Right, 0.25f);
		const WbRect ap = curtain.ApertureRect(canvas);
		WB_NEAR(ap.Left(), 150.0f, 1e-2);
		WB_NEAR(ap.Right(), 750.0f, 1e-2);
		WB_NEAR(ap.Top(), 120.0f, 1e-2);
		WB_NEAR(ap.Bottom(), 540.0f, 1e-2);
		WB_CHECK(curtain.CoveredRects(canvas).size() == 4);
		WB_CHECK(curtain.HitTestEdge(canvas, { 500.0f, 122.0f }) == WbCurtainEdge::Top);
		WB_CHECK(curtain.HitTestEdge(canvas, { 150.0f, 300.0f }) == WbCurtainEdge::Left);
		curtain.TogglePeek();
		WB_NEAR(curtain.EffectiveOpacity(), curtain.peekOpacity, 1e-3);

		// Spotlight
		WbSpotlight spot;
		spot.active = true;
		spot.shape = WbSpotlightShape::Circle;
		spot.center = { 400.0f, 300.0f };
		spot.SetRadius(100.0f);
		spot.SetDimOpacity(0.1f);
		WB_NEAR(spot.dimOpacity, 0.2f, 1e-3);
		spot.SetDimOpacity(1.5f);
		WB_NEAR(spot.dimOpacity, 0.95f, 1e-3);
		WB_CHECK(spot.IsPointInsideAperture({ 420.0f, 310.0f }));
		WB_CHECK(!spot.IsPointInsideAperture({ 550.0f, 300.0f }));
		WB_CHECK(spot.HitTest({ 400.0f, 300.0f }) == WbSpotlightHit::Move);
		WB_CHECK(spot.HitTest({ 500.0f, 300.0f }) == WbSpotlightHit::ResizeRadius);
		spot.ApplyDrag(WbSpotlightHit::ResizeRadius, { 30.0f, 0.0f });
		WB_NEAR(spot.radiusPx, 130.0f, 1e-3);

		spot.ToggleShape();
		spot.SetRectSize(200.0f, 120.0f);
		WB_CHECK(spot.HitTest({ 500.0f, 300.0f }) == WbSpotlightHit::ResizeRight);
		spot.ApplyDrag(WbSpotlightHit::ResizeRight, { 40.0f, 0.0f });
		WB_NEAR(spot.rectWidthPx, 240.0f, 1e-3);

		// Magnifier
		WbMagnifier mag;
		mag.center = { 500.0f, 400.0f };
		mag.SetRadius(120.0f);
		mag.SetZoom(1.0f);
		WB_NEAR(mag.zoom, 1.5f, 1e-3);
		mag.AdjustZoomByWheel(2.0f, 0.5f);
		WB_NEAR(mag.zoom, 2.5f, 1e-3);
		mag.AdjustZoomByWheel(10.0f, 0.5f);
		WB_NEAR(mag.zoom, 4.0f, 1e-3);
		const WbRect src = mag.SourceRect();
		WB_NEAR(src.width, 60.0f, 1e-3);
		WB_CHECK(mag.ContainsPoint({ 500.0f, 450.0f }));
		mag.ToggleShape();
		WB_CHECK(mag.shape == WbMagnifierShape::Square);
		WB_CHECK(mag.ContainsPoint({ 615.0f, 515.0f }));
	}

	void TestScratchMask()
	{
		WbMaskData mask;
		WbScratchMask::InitMask(mask, { 0.0f, 0.0f, 200.0f, 100.0f }, 40, 20);
		WB_NEAR(WbScratchMask::RevealedRatio(mask), 0.0f, 1e-4);
		WB_CHECK(WbScratchMask::SampleAlphaAt(mask, { 100.0f, 50.0f }) == 255);

		WB_CHECK(WbScratchMask::EraseCircle(mask, { 100.0f, 50.0f }, 30.0f, false));
		WB_CHECK(WbScratchMask::SampleAlphaAt(mask, { 100.0f, 50.0f }) == 0);
		const float r1 = WbScratchMask::RevealedRatio(mask);
		WB_CHECK(r1 > 0.05f && r1 < 0.5f);

		WB_CHECK(WbScratchMask::RestoreCircle(mask, { 100.0f, 50.0f }, 30.0f, false));
		WB_NEAR(WbScratchMask::RevealedRatio(mask), 0.0f, 1e-4);

		WbScratchMask::RevealAll(mask);
		WB_NEAR(WbScratchMask::RevealedRatio(mask), 1.0f, 1e-4);
		WbScratchMask::CoverAll(mask);
		WB_NEAR(WbScratchMask::RevealedRatio(mask), 0.0f, 1e-4);
	}

	void TestBoardInBoard()
	{
		WbBoardInBoardManager mgr;
		const WbId id1 = mgr.AddBoard("Draft 1", { 100.0f, 100.0f, 400.0f, 300.0f }).id;
		const WbId id2 = mgr.AddBoard("Draft 2", { 160.0f, 140.0f, 400.0f, 300.0f }).id;
		WB_CHECK(mgr.Boards().size() == 2);
		WB_CHECK(mgr.ActiveBoardId() == id2);
		WB_CHECK(mgr.BringToFront(id1));
		WB_CHECK(mgr.ActiveBoardId() == id1);

		WbMiniBoard* found = mgr.FindBoard(id1);
		WB_CHECK(found != nullptr);
		if (!found) return;

		WbStrokeData st;
		st.color = WbColor::Yellow();
		st.baseWidth = 4.0f;
		st.points = { { 120.0f, 160.0f, 1.0f, 0.0f }, { 260.0f, 220.0f, 1.0f, 0.1f } };
		found->AddStroke(st);
		WB_CHECK(found->CurrentPage().strokes.size() == 1);
		WB_CHECK(found->Undo());
		WB_CHECK(found->CurrentPage().strokes.empty());
		WB_CHECK(found->Redo());
		WB_CHECK(found->CurrentPage().strokes.size() == 1);

		// Multi-page isolation
		found->AddPage();
		WB_CHECK(found->pages.size() == 2);
		WB_CHECK(found->CurrentPage().strokes.empty());
		WB_CHECK(found->PrevPage());
		WB_CHECK(found->CurrentPage().strokes.size() == 1);

		// Stamp onto main canvas
		const WbObject stamp = found->ExportStampObject(99, { 500.0f, 250.0f }, 800.0f);
		WB_CHECK(stamp.id == 99);
		WB_CHECK(stamp.kind == WbObjectKind::StrokeGroup);
		WB_CHECK(stamp.strokes.size() == 1);
		WB_NEAR(stamp.transform.tx, 500.0f, 1e-3);
		WB_NEAR(stamp.transform.ty, 250.0f, 1e-3);
		WB_NEAR(stamp.localBounds.width, 800.0f, 1e-3);
		// Stroke point (120 - 100) * 2 = 40
		WB_NEAR(stamp.strokes[0].points[0].x, 40.0f, 1e-2);
		WB_NEAR(stamp.strokes[0].baseWidth, 8.0f, 1e-2);

		// Hit tests
		WB_CHECK(found->HitTest({ 490.0f, 116.0f }) == WbMiniBoardHit::CloseButton);
		WB_CHECK(found->HitTest({ 490.0f, 390.0f }) == WbMiniBoardHit::ResizeSE);
		WB_CHECK(found->HitTest({ 250.0f, 250.0f }) == WbMiniBoardHit::Canvas);

		WB_CHECK(mgr.RemoveBoard(id1));
		WB_CHECK(mgr.Boards().size() == 1);
	}

	void TestTimerRollCallDiceLot()
	{
		// Countdown + alarm edge + formatting
		WbClassroomTimer timer;
		timer.SetCountdown(65.0);
		WB_CHECK(timer.Formatted() == "01:05");
		timer.Start();
		WB_CHECK(!timer.Tick(5.0));
		WB_CHECK(timer.Formatted() == "01:00");
		WB_CHECK(!timer.Tick(59.0));
		WB_CHECK(timer.Formatted() == "00:01");
		WB_CHECK(timer.Tick(1.5)); // Edge trigger!
		WB_CHECK(timer.IsAlarmTriggered());
		WB_CHECK(!timer.IsRunning());
		WB_CHECK(timer.Formatted() == "00:00");
		WB_CHECK(!timer.Tick(1.0)); // Must not re-trigger!

		timer.SetStopwatch();
		timer.Start();
		WB_CHECK(!timer.Tick(3661.2));
		WB_CHECK(timer.Formatted() == "01:01:01");

		// Roll call without replacement across full cycle
		WbRandomRollCall rc;
		rc.Seed(42);
		rc.SetRosterFromText("张三\n李四,王五\t赵六，钱七");
		WB_CHECK(rc.Roster().size() == 5);
		const auto cycle1 = rc.Draw(5);
		WB_CHECK(cycle1.size() == 5);
		std::set<std::string> uniq(cycle1.begin(), cycle1.end());
		WB_CHECK(uniq.size() == 5);
		WB_CHECK(rc.RemainingCount() == 0);
		const auto nextPick = rc.Draw(1);
		WB_CHECK(nextPick.size() == 1);
		WB_CHECK(rc.CycleCount() == 1);
		WB_CHECK(nextPick[0] != cycle1.back()); // No immediate boundary repeat

		// Dice deterministic seed
		WbDiceRoller d1;
		WbDiceRoller d2;
		d1.Seed(12345);
		d2.Seed(12345);
		d1.SetDiceCount(4);
		d2.SetDiceCount(4);
		const auto r1 = d1.Roll();
		const auto r2 = d2.Roll();
		WB_CHECK(r1 == r2);
		WB_CHECK(r1.size() == 4);
		int sum = 0;
		for (int v : r1)
		{
			WB_CHECK(v >= 1 && v <= 6);
			sum += v;
		}
		WB_CHECK(d1.LastSum() == sum);

		// Lot draw without replacement
		WbLotDraw lot;
		lot.Seed(7);
		lot.SetOptionsFromText("A, B; C、D");
		lot.SetRemoveAfterDraw(true);
		WB_CHECK(lot.Options().size() == 4);
		std::set<std::string> lots;
		for (int i = 0; i < 4; ++i)
		{
			lots.insert(lot.DrawOne());
		}
		WB_CHECK(lots.size() == 4);
		WB_CHECK(lot.RemainingCount() == 0);
		WB_CHECK(!lot.DrawOne().empty()); // Auto-refills cycle
	}

	void TestMindMapLayouts()
	{
		auto buildSample = [](WbMindMapLayout layout) -> WbMindMapData
		{
			WbMindMapData mm;
			mm.layout = layout;
			WbMindMapEngine::InitDefaultMap(mm, "课程总览", 1);
			const WbId b1 = WbMindMapEngine::AddChild(mm, 1, "第一章");
			const WbId b2 = WbMindMapEngine::AddChild(mm, 1, "第二章");
			const WbId b3 = WbMindMapEngine::AddChild(mm, 1, "第三章");
			const WbId b4 = WbMindMapEngine::AddChild(mm, 1, "第四章");
			(void)WbMindMapEngine::AddChild(mm, b1, "子节 1.1");
			(void)WbMindMapEngine::AddChild(mm, b1, "子节 1.2");
			(void)WbMindMapEngine::AddChild(mm, b2, "子节 2.1");
			(void)WbMindMapEngine::AddSibling(mm, b3, "插队章节");
			(void)b4;
			return mm;
		};

		auto checkNoOverlap = [](const WbMindMapData& mm, const WbMindMapLayoutResult& res)
		{
			std::vector<WbRect> rects;
			for (WbId id : res.visibleNodeIds)
			{
				const auto* n = WbMindMapEngine::FindNode(mm, id);
				WB_CHECK(n != nullptr);
				if (n) rects.push_back(n->rect);
			}
			for (std::size_t i = 0; i < rects.size(); ++i)
			{
				for (std::size_t j = i + 1; j < rects.size(); ++j)
				{
					WB_CHECK(!rects[i].Intersects(rects[j]));
				}
			}
		};

		// TreeRight
		{
			auto mm = buildSample(WbMindMapLayout::TreeRight);
			const auto res = WbMindMapEngine::ComputeLayout(mm, { 0.0f, 0.0f });
			WB_CHECK(res.visibleNodeIds.size() == mm.nodes.size());
			WB_CHECK(res.edges.size() == mm.nodes.size() - 1);
			checkNoOverlap(mm, res);
			const auto* root = WbMindMapEngine::FindNode(mm, mm.rootId);
			for (WbId id : res.visibleNodeIds)
			{
				if (id != mm.rootId)
				{
					const auto* n = WbMindMapEngine::FindNode(mm, id);
					WB_CHECK(n && n->rect.Left() > root->rect.Right());
				}
			}
		}

		// MindMapRadial (balanced left/right split)
		{
			auto mm = buildSample(WbMindMapLayout::MindMapRadial);
			const auto res = WbMindMapEngine::ComputeLayout(mm, { 400.0f, 300.0f });
			checkNoOverlap(mm, res);
			const auto* root = WbMindMapEngine::FindNode(mm, mm.rootId);
			int leftCount = 0;
			int rightCount = 0;
			for (const auto& n : mm.nodes)
			{
				if (n.parentId == mm.rootId)
				{
					if (n.rect.CenterX() < root->rect.CenterX()) ++leftCount;
					else ++rightCount;
				}
			}
			WB_CHECK(leftCount > 0 && rightCount > 0);
		}

		// OrgChartDown
		{
			auto mm = buildSample(WbMindMapLayout::OrgChartDown);
			const auto res = WbMindMapEngine::ComputeLayout(mm, { 0.0f, 0.0f });
			checkNoOverlap(mm, res);
			const auto* root = WbMindMapEngine::FindNode(mm, mm.rootId);
			for (WbId id : res.visibleNodeIds)
			{
				if (id != mm.rootId)
				{
					const auto* n = WbMindMapEngine::FindNode(mm, id);
					WB_CHECK(n && n->rect.Top() > root->rect.Bottom());
				}
			}

			// Collapse hides descendants
			const WbId firstChild = mm.nodes[1].id;
			WB_CHECK(WbMindMapEngine::ToggleCollapse(mm, firstChild));
			const auto collapsed = WbMindMapEngine::ComputeLayout(mm, { 0.0f, 0.0f });
			WB_CHECK(collapsed.visibleNodeIds.size() < res.visibleNodeIds.size());

			// MoveNode rejects cycle & DeleteSubtree removes subtree cleanly
			WbId grandChild = kWbInvalidId;
			for (const auto& n : mm.nodes)
			{
				if (n.parentId == firstChild)
				{
					grandChild = n.id;
					break;
				}
			}
			WB_CHECK(grandChild != kWbInvalidId);
			WB_CHECK(!WbMindMapEngine::MoveNode(mm, firstChild, grandChild)); // cycle rejected
			WB_CHECK(WbMindMapEngine::DeleteSubtree(mm, mm.rootId) == 0);
			const std::size_t removed = WbMindMapEngine::DeleteSubtree(mm, firstChild);
			WB_CHECK(removed >= 2);
		}
	}
}

int RunWbProToolsTests()
{
	g_failures = 0;
	TestRuler();
	TestSetSquare();
	TestProtractorAndCompass();
	TestFunctionPlotter();
	TestSolids3D();
	TestSmartPenRecognizer();
	TestOverlays();
	TestScratchMask();
	TestBoardInBoard();
	TestTimerRollCallDiceLot();
	TestMindMapLayouts();

	if (g_failures == 0)
	{
		std::cout << "[PASS] RunWbProToolsTests: all checks passed.\n";
	}
	else
	{
		std::cerr << "[FAIL] RunWbProToolsTests: " << g_failures << " failure(s).\n";
	}
	return g_failures;
}

#ifdef WB_PRO_STANDALONE_TEST
int main()
{
	return RunWbProToolsTests() == 0 ? 0 : 1;
}
#endif
