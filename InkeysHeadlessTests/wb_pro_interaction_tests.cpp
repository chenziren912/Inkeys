#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

#include "../Inkeys/Inkeys/Drawing/Draw3/WhiteboardPro/WhiteboardPro.Interaction.h"

namespace
{
	using namespace Inkeys::WhiteboardPro;

	struct Checks
	{
		int failures = 0;

		void operator()(bool cond, const char* name)
		{
			if (cond)
			{
				return;
			}
			++failures;
			std::cerr << "FAIL [wb_pro_interaction]: " << name << '\n';
		}

		void Near(float actual, float expected, float eps, const char* name)
		{
			if (std::fabs(actual - expected) <= eps)
			{
				return;
			}
			++failures;
			std::cerr << "FAIL [wb_pro_interaction]: " << name
				<< " (actual=" << actual << ", expected=" << expected << ", eps=" << eps << ")\n";
		}

		void Near(double actual, double expected, double eps, const char* name)
		{
			if (std::fabs(actual - expected) <= eps)
			{
				return;
			}
			++failures;
			std::cerr << "FAIL [wb_pro_interaction]: " << name
				<< " (actual=" << actual << ", expected=" << expected << ", eps=" << eps << ")\n";
		}
	};

	WbObject MakeRectObject(
		WbId id,
		float x,
		float y,
		float w,
		float h,
		float rotRad = 0.0f,
		std::int32_t zOrder = 0)
	{
		WbObject obj;
		obj.id = id;
		obj.kind = WbObjectKind::Shape;
		obj.shape.kind = WbShapeKind::Rect;
		obj.shape.fillColor = WbColor::Blue();
		obj.shape.strokeWidth = 2.0f;
		obj.zOrder = zOrder;
		obj.localBounds = { 0.0f, 0.0f, w, h };
		const WbVec2 center{ x + w * 0.5f, y + h * 0.5f };
		const float c = std::cos(rotRad);
		const float s = std::sin(rotRad);
		const float hw = w * 0.5f;
		const float hh = h * 0.5f;
		obj.transform.scaleX = 1.0f;
		obj.transform.scaleY = 1.0f;
		obj.transform.rotationRad = rotRad;
		obj.transform.tx = center.x - (hw * c - hh * s);
		obj.transform.ty = center.y - (hw * s + hh * c);
		return obj;
	}

	void TestViewport(Checks& check)
	{
		WbViewport vp;
		vp.panX = -140.5;
		vp.panY = 82.25;
		vp.zoom = 1.75f;

		const WbVec2 sampleWorld{ 320.0f, -190.0f };
		const WbVec2 screen = vp.WorldToScreen(sampleWorld);
		const WbVec2 roundTrip = vp.ScreenToWorld(screen);
		check.Near(roundTrip.x, sampleWorld.x, 1e-3f, "viewport round-trip x");
		check.Near(roundTrip.y, sampleWorld.y, 1e-3f, "viewport round-trip y");

		// Zoom clamps to [0.1, 8.0].
		vp.SetZoom(0.01f);
		check.Near(vp.zoom, WbViewport::kMinZoom, 1e-5f, "viewport clamp min zoom");
		vp.SetZoom(50.0f);
		check.Near(vp.zoom, WbViewport::kMaxZoom, 1e-5f, "viewport clamp max zoom");

		// ZoomAtPoint keeps world point under screen anchor invariant.
		vp.panX = 50.0;
		vp.panY = -30.0;
		vp.zoom = 1.25f;
		const WbVec2 anchor{ 640.0f, 360.0f };
		const WbVec2 worldBefore = vp.ScreenToWorld(anchor);
		vp.ZoomAtPoint(anchor, 3.5f);
		const WbVec2 worldAfter = vp.ScreenToWorld(anchor);
		check.Near(worldAfter.x, worldBefore.x, 1e-3f, "ZoomAtPoint invariant x");
		check.Near(worldAfter.y, worldBefore.y, 1e-3f, "ZoomAtPoint invariant y");
		check.Near(vp.zoom, 3.5f, 1e-5f, "ZoomAtPoint zoom value");

		// PanBy shifts screen coordinates directly.
		const WbVec2 screenBeforePan = vp.WorldToScreen({ 10.0f, 20.0f });
		vp.PanBy(25.0, -15.0);
		const WbVec2 screenAfterPan = vp.WorldToScreen({ 10.0f, 20.0f });
		check.Near(screenAfterPan.x - screenBeforePan.x, 25.0f, 1e-3f, "PanBy dx");
		check.Near(screenAfterPan.y - screenBeforePan.y, -15.0f, 1e-3f, "PanBy dy");

		// FitBounds centers target rect and fits inside view with padding.
		const WbRect target{ 100.0f, 200.0f, 400.0f, 200.0f };
		vp.FitBounds(target, 1000.0f, 600.0f, 100.0f);
		check.Near(vp.zoom, 2.0f, 1e-3f, "FitBounds zoom");
		const WbVec2 centerScreen = vp.WorldToScreen(target.Center());
		check.Near(centerScreen.x, 500.0f, 1e-2f, "FitBounds center x");
		check.Near(centerScreen.y, 300.0f, 1e-2f, "FitBounds center y");

		// Reset100 and page sync.
		vp.Reset100(true);
		check.Near(vp.zoom, 1.0f, 1e-5f, "Reset100 zoom");
		check.Near(vp.panX, 0.0, 1e-5, "Reset100 panX");
		WbPage page;
		vp.panX = 12.5;
		vp.panY = -7.5;
		vp.zoom = 2.2f;
		vp.SaveToPage(page);
		WbViewport loaded;
		loaded.LoadFromPage(page);
		check.Near(loaded.panX, 12.5, 1e-5, "LoadFromPage panX");
		check.Near(loaded.panY, -7.5, 1e-5, "LoadFromPage panY");
		check.Near(loaded.zoom, 2.2f, 1e-5f, "LoadFromPage zoom");
	}

	void TestMultiTouchPinchPan(Checks& check)
	{
		WbViewport vp;
		WbMultiTouchState mt;
		check(!mt.PointerDown(1, { 100.0f, 200.0f }), "first finger does not start pinch");
		check(!mt.PointerMove(1, { 150.0f, 200.0f }, vp), "single finger move does not pinch-pan");
		// Finger 1 is now at (150, 200); place finger 2 at (350, 200) -> separation = 200, midpoint = (250, 200).
		check(mt.PointerDown(2, { 350.0f, 200.0f }), "second finger starts pinch");
		check(mt.IsPinching(), "IsPinching true with 2 contacts");

		const WbVec2 initialMid{ 250.0f, 200.0f };
		const WbVec2 anchorWorld = vp.ScreenToWorld(initialMid);

		// Double finger separation from 200 -> 400 AND shift midpoint by (+40, -30) -> (290, 170).
		check(mt.PointerMove(1, { 90.0f, 170.0f }, vp), "pinch move finger 1");
		check(mt.PointerMove(2, { 490.0f, 170.0f }, vp), "pinch move finger 2");

		const WbVec2 finalMid{ 290.0f, 170.0f };
		const WbVec2 anchorAfter = vp.ScreenToWorld(finalMid);
		check.Near(vp.zoom, 2.0f, 1e-2f, "pinch doubles zoom");
		check.Near(anchorAfter.x, anchorWorld.x, 0.5f, "pinch-pan midpoint invariant x");
		check.Near(anchorAfter.y, anchorWorld.y, 0.5f, "pinch-pan midpoint invariant y");

		check(mt.PointerUp(1), "pointer up removes contact");
		check(!mt.IsPinching(), "IsPinching false with 1 contact");
		mt.Reset();
		check(mt.ActiveCount() == 0, "multi-touch Reset clears all");
	}

	void TestHitTesting(Checks& check)
	{
		// Rotated rectangle 200x40 centered at (200, 200), rotated 45 deg.
		const float rad45 = static_cast<float>(kWbPi * 0.25);
		const WbObject rotRect = MakeRectObject(1, 100.0f, 180.0f, 200.0f, 40.0f, rad45, 0);
		check(HitTestObject(rotRect, { 200.0f, 200.0f }, 1.0f), "rotated rect center hit");
		const WbVec2 alongMajor{ 200.0f + std::cos(rad45) * 80.0f, 200.0f + std::sin(rad45) * 80.0f };
		check(HitTestObject(rotRect, alongMajor, 1.0f), "rotated rect interior along axis hit");
		// Point inside world AABB (top-left of axis-aligned box) but outside rotated rect!
		check(!HitTestObject(rotRect, { 140.0f, 260.0f }, 1.0f), "rotated rect misses empty AABB corner");

		// Ellipse hit vs AABB corner miss.
		WbObject ellipse = MakeRectObject(2, 0.0f, 0.0f, 200.0f, 100.0f);
		ellipse.shape.kind = WbShapeKind::Ellipse;
		check(HitTestObject(ellipse, { 100.0f, 50.0f }, 1.0f), "ellipse center hit");
		check(!HitTestObject(ellipse, { 5.0f, 5.0f }, 1.0f), "ellipse misses AABB corner");

		// Triangle hit vs empty upper-left AABB corner.
		WbObject tri = MakeRectObject(3, 0.0f, 0.0f, 100.0f, 100.0f);
		tri.shape.kind = WbShapeKind::Triangle;
		check(HitTestObject(tri, { 50.0f, 70.0f }, 1.0f), "triangle interior hit");
		check(!HitTestObject(tri, { 10.0f, 10.0f }, 1.0f), "triangle misses upper-left corner");

		// Diamond & Star5.
		WbObject diamond = MakeRectObject(4, 0.0f, 0.0f, 100.0f, 100.0f);
		diamond.shape.kind = WbShapeKind::Diamond;
		check(HitTestObject(diamond, { 50.0f, 50.0f }, 1.0f), "diamond center hit");
		check(!HitTestObject(diamond, { 5.0f, 5.0f }, 1.0f), "diamond misses corner");

		WbObject star = MakeRectObject(5, 0.0f, 0.0f, 100.0f, 100.0f);
		star.shape.kind = WbShapeKind::Star5;
		check(HitTestObject(star, { 50.0f, 50.0f }, 1.0f), "star5 center hit");
		check(HitTestObject(star, { 50.0f, 5.0f }, 1.0f), "star5 top tip hit");
		check(!HitTestObject(star, { 5.0f, 5.0f }, 1.0f), "star5 misses corner");

		// Stroke polyline with stroke width + rotation.
		WbObject strokeObj;
		strokeObj.id = 6;
		strokeObj.kind = WbObjectKind::StrokeGroup;
		WbStrokeData sd;
		sd.baseWidth = 10.0f;
		sd.points = { { 0.0f, 0.0f, 1.0f, 0.0f }, { 100.0f, 0.0f, 1.0f, 0.1f } };
		strokeObj.strokes.push_back(sd);
		strokeObj.transform.tx = 50.0f;
		strokeObj.transform.ty = 50.0f;
		strokeObj.localBounds = { -5.0f, -5.0f, 110.0f, 10.0f };
		check(HitTestObject(strokeObj, { 100.0f, 54.0f }, 1.0f), "stroke hit within width+tol");
		check(!HitTestObject(strokeObj, { 100.0f, 80.0f }, 1.0f), "stroke miss far away");

		// MindMap node id hit testing + collapsed child skipped.
		WbObject mm;
		mm.id = 7;
		mm.kind = WbObjectKind::MindMap;
		mm.mindMap.rootId = 10;
		mm.mindMap.nodes = {
			{ 10, kWbInvalidId, "Root", WbColor::Blue(), WbColor::White(), false, { 0.0f, 0.0f, 100.0f, 40.0f } },
			{ 11, 10, "CollapsedParent", WbColor::Green(), WbColor::White(), true, { 150.0f, 0.0f, 120.0f, 40.0f } },
			{ 12, 11, "HiddenChild", WbColor::Orange(), WbColor::White(), false, { 320.0f, 0.0f, 100.0f, 40.0f } }
		};
		WbId hitNode = kWbInvalidId;
		check(HitTestObject(mm, { 200.0f, 20.0f }, 1.0f, {}, &hitNode) && hitNode == 11, "mindmap returns hit node id");
		check(!HitTestObject(mm, { 360.0f, 20.0f }, 1.0f, {}, &hitNode), "mindmap skips child of collapsed parent");

		// Mask alpha pass-through vs covered hit.
		WbObject mask;
		mask.id = 8;
		mask.kind = WbObjectKind::Mask;
		mask.mask.bounds = { 0.0f, 0.0f, 100.0f, 100.0f };
		mask.mask.gridW = 2;
		mask.mask.gridH = 1;
		mask.mask.alpha = { 255, 0 }; // Left covered, right revealed.
		mask.localBounds = mask.mask.bounds;
		WbHitTestOptions tight;
		tight.tolerancePx = 0.0f;
		check(HitTestObject(mask, { 25.0f, 50.0f }, 1.0f, tight), "mask hits covered cell");
		check(!HitTestObject(mask, { 75.0f, 50.0f }, 1.0f, tight), "mask passes through revealed cell");

		// Page z-order top-down, hidden & locked filtering.
		WbPage page;
		WbObject bottom = MakeRectObject(20, 0.0f, 0.0f, 100.0f, 100.0f, 0.0f, 1);
		WbObject top = MakeRectObject(21, 0.0f, 0.0f, 100.0f, 100.0f, 0.0f, 5);
		WbObject topLocked = MakeRectObject(22, 0.0f, 0.0f, 100.0f, 100.0f, 0.0f, 10);
		topLocked.locked = true;
		WbObject topHidden = MakeRectObject(23, 0.0f, 0.0f, 100.0f, 100.0f, 0.0f, 20);
		topHidden.hidden = true;
		page.objects = { bottom, top, topLocked, topHidden };

		const WbHitResult rDefault = HitTestPage(page, { 50.0f, 50.0f }, 1.0f);
		check(rDefault.objectId == 21 && !rDefault.hitLocked, "HitTestPage skips hidden/locked and returns highest z");
		WbHitTestOptions incLocked;
		incLocked.includeLocked = true;
		const WbHitResult rLocked = HitTestPage(page, { 50.0f, 50.0f }, 1.0f, incLocked);
		check(rLocked.objectId == 22 && rLocked.hitLocked, "HitTestPage returns locked when includeLocked=true");
	}

	void TestSelectionMarqueeLassoAndDoubleClick(Checks& check)
	{
		WbDocumentStore store;
		WbInteractionController ic;

		const WbId idA = store.AddObject(MakeRectObject(0, 100.0f, 100.0f, 80.0f, 80.0f, 0.0f, 1));
		const WbId idB = store.AddObject(MakeRectObject(0, 300.0f, 100.0f, 80.0f, 80.0f, 0.0f, 2));
		WbObject lockedObj = MakeRectObject(0, 100.0f, 250.0f, 80.0f, 80.0f, 0.0f, 3);
		lockedObj.locked = true;
		const WbId idLocked = store.AddObject(lockedObj);

		WbObject textObj;
		textObj.kind = WbObjectKind::Text;
		textObj.localBounds = { 0.0f, 0.0f, 120.0f, 40.0f };
		textObj.transform.tx = 500.0f;
		textObj.transform.ty = 100.0f;
		textObj.text.text = "Hello";
		const WbId idText = store.AddObject(textObj);

		// Point click + Shift toggle multi-select.
		ic.OnPointerDown(store, { { 140.0f, 140.0f }, 0.0, {} });
		ic.OnPointerUp(store, { { 140.0f, 140.0f }, 0.05, {} });
		check(ic.SelectedIds().size() == 1 && ic.IsSelected(idA), "point click selects A");

		ic.OnPointerDown(store, { { 340.0f, 140.0f }, 0.2, { true, false, false } });
		ic.OnPointerUp(store, { { 340.0f, 140.0f }, 0.25, { true, false, false } });
		check(ic.SelectedIds().size() == 2 && ic.IsSelected(idA) && ic.IsSelected(idB), "Shift toggle adds B");

		ic.OnPointerDown(store, { { 140.0f, 140.0f }, 0.4, { false, true, false } });
		ic.OnPointerUp(store, { { 140.0f, 140.0f }, 0.45, { false, true, false } });
		check(ic.SelectedIds().size() == 1 && ic.IsSelected(idB), "Ctrl toggle removes A");

		// Double-click on Text requests inline edit.
		ic.OnPointerDown(store, { { 550.0f, 120.0f }, 1.0, {} });
		ic.OnPointerUp(store, { { 550.0f, 120.0f }, 1.05, {} });
		const WbInteractionEvent dblEvt = ic.OnPointerDown(store, { { 551.0f, 121.0f }, 1.2, {} });
		ic.OnPointerUp(store, { { 551.0f, 121.0f }, 1.25, {} });
		check(dblEvt.kind == WbInteractionEventKind::RequestInlineEdit && dblEvt.objectId == idText,
			"double-click emits RequestInlineEdit");

		// Marquee Intersect selects A (partially overlapped) & skips locked.
		ic.SetMarqueeMode(WbMarqueeMode::Intersect);
		ic.OnPointerDown(store, { { 50.0f, 50.0f }, 2.0, {} });
		ic.OnPointerMove(store, { { 130.0f, 320.0f }, 2.1, {} });
		ic.OnPointerUp(store, { { 130.0f, 320.0f }, 2.2, {} });
		check(ic.SelectedIds().size() == 1 && ic.IsSelected(idA) && !ic.IsSelected(idLocked),
			"marquee Intersect selects partial A and skips locked");

		// Marquee Enclose requires full containment.
		ic.SetMarqueeMode(WbMarqueeMode::Enclose);
		ic.OnPointerDown(store, { { 50.0f, 50.0f }, 3.0, {} });
		ic.OnPointerMove(store, { { 130.0f, 200.0f }, 3.1, {} });
		ic.OnPointerUp(store, { { 130.0f, 200.0f }, 3.2, {} });
		check(ic.SelectedIds().empty(), "marquee Enclose rejects partial A");

		ic.OnPointerDown(store, { { 50.0f, 50.0f }, 4.0, {} });
		ic.OnPointerMove(store, { { 400.0f, 200.0f }, 4.1, {} });
		ic.OnPointerUp(store, { { 400.0f, 200.0f }, 4.2, {} });
		check(ic.SelectedIds().size() == 2 && ic.IsSelected(idA) && ic.IsSelected(idB),
			"marquee Enclose selects fully contained A and B");

		// Freehand Lasso polygon selects diagonal surrounding B only (not A or Text).
		ic.SetTool(WbToolMode::Lasso);
		ic.OnPointerDown(store, { { 280.0f, 80.0f }, 5.0, {} });
		ic.OnPointerMove(store, { { 410.0f, 80.0f }, 5.1, {} });
		ic.OnPointerMove(store, { { 410.0f, 210.0f }, 5.2, {} });
		ic.OnPointerMove(store, { { 280.0f, 210.0f }, 5.3, {} });
		ic.OnPointerUp(store, { { 280.0f, 80.0f }, 5.4, {} });
		check(ic.SelectedIds().size() == 1 && ic.IsSelected(idB), "lasso selects enclosed B only");

		// SelectAll / ClearSelection.
		ic.SelectAll(store, false);
		check(ic.SelectedIds().size() == 3 && !ic.IsSelected(idLocked), "SelectAll excludes locked");
		ic.ClearSelection();
		check(ic.SelectedIds().empty(), "ClearSelection empties selection");
	}

	void TestHandlesResizeAndRotationSnap(Checks& check)
	{
		WbDocumentStore store;
		WbInteractionController ic;

		const WbId id = store.AddObject(MakeRectObject(0, 100.0f, 100.0f, 100.0f, 50.0f));
		ic.SelectSingle(id, &store);

		// Verify all 9 handles and zoom-invariant screen hit testing.
		for (float z : { 0.25f, 1.0f, 4.0f })
		{
			ic.Viewport().SetZoom(z);
			const auto box = ic.GetSelectionOrientedBox(store);
			const auto handles = GetTransformHandles(box, ic.Viewport(), 28.0f);
			check(handles[0].kind == WbHandleKind::NW && handles[4].kind == WbHandleKind::SE && handles[8].kind == WbHandleKind::Rotate,
				"handle ordering NW..W..Rotate");
			const WbVec2 probeSE = handles[4].screenPos + WbVec2{ 7.0f, 0.0f };
			check(HitTestTransformHandles(box, probeSE, ic.Viewport(), 10.0f, 28.0f) == WbHandleKind::SE,
				"zoom-invariant SE handle hit");
			check(HitTestTransformHandles(box, handles[8].screenPos, ic.Viewport(), 10.0f, 28.0f) == WbHandleKind::Rotate,
				"zoom-invariant Rotate knob hit");
		}

		// Reset to zoom=1 for transform math checks.
		ic.ResetViewport100(true);
		const auto initHandles = ic.GetActiveHandles(store);
		const WbVec2 nwBefore = initHandles[0].worldPos;

		// SE resize without modifiers keeps NW fixed.
		ic.OnPointerDown(store, { initHandles[4].screenPos, 0.0, {} });
		ic.OnPointerMove(store, { initHandles[4].screenPos + WbVec2{ 100.0f, 50.0f }, 0.1, {} });
		ic.OnPointerUp(store, { initHandles[4].screenPos + WbVec2{ 100.0f, 50.0f }, 0.2, {} });
		const WbObject* afterSE = store.GetObjectOnActivePage(id);
		check(afterSE != nullptr, "object exists after SE resize");
		check.Near(afterSE->WorldBounds().width, 200.0f, 0.5f, "SE resize width");
		check.Near(afterSE->WorldBounds().height, 100.0f, 0.5f, "SE resize height");
		check.Near(afterSE->WorldCorners()[0].x, nwBefore.x, 0.5f, "SE resize anchors NW x");
		check.Near(afterSE->WorldCorners()[0].y, nwBefore.y, 0.5f, "SE resize anchors NW y");

		// Undo SE resize -> back to 100x50 in 1 step.
		check(store.Undo(), "undo SE resize");
		check.Near(store.GetObjectOnActivePage(id)->WorldBounds().width, 100.0f, 0.5f, "undo restores width");

		// Shift aspect-ratio lock on SE drag (100x50 dragged +100x+10 -> 200x100!).
		const auto h2 = ic.GetActiveHandles(store);
		ic.OnPointerDown(store, { h2[4].screenPos, 1.0, { true, false, false } });
		ic.OnPointerMove(store, { h2[4].screenPos + WbVec2{ 100.0f, 10.0f }, 1.1, { true, false, false } });
		ic.OnPointerUp(store, { h2[4].screenPos + WbVec2{ 100.0f, 10.0f }, 1.2, { true, false, false } });
		const WbRect shiftBox = store.GetObjectOnActivePage(id)->WorldBounds();
		check.Near(shiftBox.width / shiftBox.height, 2.0f, 0.02f, "Shift aspect-ratio preserved");
		check(store.Undo(), "undo Shift resize");

		// Alt center-outward resize on E handle keeps center fixed.
		const auto h3 = ic.GetActiveHandles(store);
		const WbVec2 centerBefore = store.GetObjectOnActivePage(id)->WorldBounds().Center();
		ic.OnPointerDown(store, { h3[3].screenPos, 2.0, { false, false, true } });
		ic.OnPointerMove(store, { h3[3].screenPos + WbVec2{ 30.0f, 0.0f }, 2.1, { false, false, true } });
		ic.OnPointerUp(store, { h3[3].screenPos + WbVec2{ 30.0f, 0.0f }, 2.2, { false, false, true } });
		const WbRect altBox = store.GetObjectOnActivePage(id)->WorldBounds();
		check.Near(altBox.width, 160.0f, 0.5f, "Alt center-outward doubles delta");
		check.Near(altBox.Center().x, centerBefore.x, 0.5f, "Alt resize preserves center x");
		check(store.Undo(), "undo Alt resize");

		// Rotation knob with Shift 15-degree snap (~19 deg -> snaps to 15 deg).
		const auto h4 = ic.GetActiveHandles(store);
		const WbVec2 pivot = store.GetObjectOnActivePage(id)->WorldBounds().Center();
		const float rDist = WbVec2::Distance(h4[8].screenPos, pivot);
		const float targetAngle = static_cast<float>(-kWbPi * 0.5 + 19.0 * kWbPi / 180.0);
		const WbVec2 rotDest{ pivot.x + std::cos(targetAngle) * rDist, pivot.y + std::sin(targetAngle) * rDist };
		ic.OnPointerDown(store, { h4[8].screenPos, 3.0, { true, false, false } });
		ic.OnPointerMove(store, { rotDest, 3.1, { true, false, false } });
		ic.OnPointerUp(store, { rotDest, 3.2, { true, false, false } });
		check.Near(store.GetObjectOnActivePage(id)->transform.rotationRad,
			static_cast<float>(15.0 * kWbPi / 180.0), 1e-3f, "Shift snaps rotation to 15 deg");

		// Multi-object proportional resize doubles both objects' extents and spacing.
		WbDocumentStore multiStore;
		WbInteractionController multiIc;
		const WbId m1 = multiStore.AddObject(MakeRectObject(0, 0.0f, 0.0f, 100.0f, 100.0f, 0.0f, 1));
		const WbId m2 = multiStore.AddObject(MakeRectObject(0, 100.0f, 0.0f, 100.0f, 100.0f, 0.0f, 2));
		multiIc.SetSelection({ m1, m2 }, &multiStore);
		const auto mh = multiIc.GetActiveHandles(multiStore);
		multiIc.OnPointerDown(multiStore, { mh[4].screenPos, 0.0, {} });
		multiIc.OnPointerMove(multiStore, { mh[4].screenPos + WbVec2{ 200.0f, 100.0f }, 0.1, {} });
		multiIc.OnPointerUp(multiStore, { mh[4].screenPos + WbVec2{ 200.0f, 100.0f }, 0.2, {} });
		check.Near(multiStore.GetObjectOnActivePage(m1)->WorldBounds().width, 200.0f, 0.5f, "multi resize m1 width");
		check.Near(multiStore.GetObjectOnActivePage(m2)->WorldBounds().Left(), 200.0f, 0.5f, "multi resize m2 left");
		check.Near(multiStore.GetObjectOnActivePage(m2)->WorldBounds().height, 200.0f, 0.5f, "multi resize m2 height");

		// Rotated single-object E-handle resize keeps rotated center axis aligned & W corner fixed.
		WbDocumentStore rotStore;
		WbInteractionController rotIc;
		const WbId rid = rotStore.AddObject(MakeRectObject(0, 100.0f, 100.0f, 100.0f, 40.0f, static_cast<float>(kWbPi * 0.5), 1));
		rotIc.SelectSingle(rid, &rotStore);
		const auto rh = rotIc.GetActiveHandles(rotStore);
		const WbVec2 wFixed = rh[7].worldPos;
		const WbVec2 eDir = (rh[3].worldPos - rh[7].worldPos).Normalized();
		rotIc.OnPointerDown(rotStore, { rh[3].screenPos, 0.0, {} });
		rotIc.OnPointerMove(rotStore, { rh[3].screenPos + eDir * 50.0f, 0.1, {} });
		rotIc.OnPointerUp(rotStore, { rh[3].screenPos + eDir * 50.0f, 0.2, {} });
		const auto rhAfter = rotIc.GetActiveHandles(rotStore);
		check.Near(rhAfter[7].worldPos.x, wFixed.x, 0.5f, "rotated resize anchors W x");
		check.Near(rhAfter[7].worldPos.y, wFixed.y, 0.5f, "rotated resize anchors W y");
		check.Near(std::fabs(rotStore.GetObjectOnActivePage(rid)->transform.scaleX), 1.5f, 0.01f, "rotated resize scaleX");
	}

	void TestInfiniteCloneAndSnapGuides(Checks& check)
	{
		WbDocumentStore store;
		WbInteractionController ic;

		WbObject tmpl = MakeRectObject(0, 100.0f, 100.0f, 80.0f, 60.0f, 0.0f, 1);
		tmpl.infiniteClone = true;
		const WbId tmplId = store.AddObject(tmpl);

		const WbId targetId = store.AddObject(MakeRectObject(0, 400.0f, 300.0f, 80.0f, 60.0f, 0.0f, 2));
		(void)targetId;

		// Simple click selects template without spawning a copy.
		ic.OnPointerDown(store, { { 140.0f, 130.0f }, 0.0, {} });
		ic.OnPointerUp(store, { { 140.0f, 130.0f }, 0.05, {} });
		check(store.ActivePage()->objects.size() == 2 && ic.IsSelected(tmplId),
			"simple click selects infinite-clone template without spawning");

		// Dragging template spawns non-infinite copy and drags the copy to snap against target left edge!
		const std::size_t undoBefore = store.UndoCount();
		ic.OnPointerDown(store, { { 140.0f, 130.0f }, 1.0, {} });
		// Move to x=443 (left edge 403, within 6px of target left edge 400!).
		const WbInteractionEvent spawnEvt = ic.OnPointerMove(store, { { 443.0f, 130.0f }, 1.1, {} });
		check(spawnEvt.kind == WbInteractionEventKind::InfiniteCloneSpawned, "drag emits InfiniteCloneSpawned");
		check(!ic.ActiveSnapGuides().empty(), "snap guides populated during drag");
		check(store.ActivePage()->objects.size() == 3, "infinite clone spawned third object");
		ic.OnPointerUp(store, { { 443.0f, 130.0f }, 1.2, {} });
		check(ic.ActiveSnapGuides().empty(), "snap guides cleared on pointer-up");
		check(store.UndoCount() == undoBefore + 1, "infinite clone + drag commits single undo entry");

		const WbObject* tmplAfter = store.GetObjectOnActivePage(tmplId);
		const WbObject* cloneObj = store.GetObjectOnActivePage(spawnEvt.objectId);
		check(tmplAfter != nullptr && tmplAfter->infiniteClone && std::fabs(tmplAfter->WorldBounds().Left() - 100.0f) < 0.5f,
			"template stayed untouched with infiniteClone=true");
		check(cloneObj != nullptr && !cloneObj->infiniteClone, "clone has infiniteClone=false");
		check.Near(cloneObj->WorldBounds().Left(), 400.0f, 0.5f, "clone snapped to target left edge x=400");

		// Undo removes clone completely while keeping template!
		check(store.Undo(), "undo infinite clone drag");
		check(store.ActivePage()->objects.size() == 2 && store.GetObjectOnActivePage(tmplId) != nullptr,
			"undo removed clone cleanly");
		check(store.Redo(), "redo infinite clone drag");
		check(store.ActivePage()->objects.size() == 3, "redo restored clone");

		// Direct ComputeSmartSnap grid fallback.
		WbSnapOptions gridOpts;
		gridOpts.enabled = true;
		gridOpts.snapToObjects = false;
		gridOpts.snapToGrid = true;
		gridOpts.gridStep = 20.0f;
		gridOpts.thresholdPx = 6.0f;
		const WbSnapResult gs = ComputeSmartSnap({ 43.0f, 58.0f, 40.0f, 40.0f }, {}, 1.0f, gridOpts);
		check(gs.snappedX && gs.snappedY, "grid snap triggered on both axes");
		check.Near(gs.snappedDelta.x, -3.0f, 1e-4f, "grid snap delta x");
		check.Near(gs.snappedDelta.y, 2.0f, 1e-4f, "grid snap delta y");
		check(!gs.guides.empty() && gs.guides[0].isGrid, "grid snap marks isGrid");
	}

	void TestClipboardGroupAndActions(Checks& check)
	{
		WbDocumentStore store;
		WbInteractionController ic;

		const WbId a = store.AddObject(MakeRectObject(0, 10.0f, 20.0f, 50.0f, 50.0f, 0.0f, 1));
		const WbId b = store.AddObject(MakeRectObject(0, 120.0f, 60.0f, 50.0f, 50.0f, 0.0f, 2));
		const WbId c = store.AddObject(MakeRectObject(0, 300.0f, 90.0f, 50.0f, 50.0f, 0.0f, 3));

		ic.SetSelection({ a, b }, &store);
		const WbId gid = ic.GroupSelection(store);
		check(gid != kWbInvalidId && ic.SelectionIsGrouped(store), "GroupSelection creates group");

		// Selecting single member expands to whole group.
		ic.SelectSingle(a, &store);
		check(ic.SelectedIds().size() == 2 && ic.IsSelected(b), "SelectSingle expands group");

		// Copy + Paste remaps group id to a fresh independent group.
		check(ic.CopySelection(store) == 2, "CopySelection copies 2");
		const auto pasted = ic.PasteClipboard(store, { 20.0f, 20.0f });
		check(pasted.size() == 2, "PasteClipboard creates 2");
		const WbId pastedGid = store.GetObjectOnActivePage(pasted[0])->groupId;
		check(pastedGid != kWbInvalidId && pastedGid != gid, "pasted group receives fresh groupId");

		// Arrow key nudge (normal = 1px, shift = 10px).
		const float xBefore = store.GetObjectOnActivePage(pasted[0])->transform.tx;
		check(ic.NudgeByArrowKey(store, 1, 0, false), "arrow nudge 1px");
		check.Near(store.GetObjectOnActivePage(pasted[0])->transform.tx - xBefore, 1.0f, 1e-3f, "nudge normal step = 1");
		check(ic.NudgeByArrowKey(store, 0, 1, true), "shift arrow nudge 10px");
		const float yAfter = store.GetObjectOnActivePage(pasted[0])->transform.ty;
		check.Near(yAfter - 40.0f, 10.0f, 1e-3f, "nudge shift step = 10");

		// Ungroup, lock, align, distribute, cut, delete.
		check(ic.UngroupSelection(store), "UngroupSelection succeeds");
		check(!ic.SelectionIsGrouped(store), "selection no longer grouped");

		ic.SelectSingle(c, &store);
		check(ic.SetSelectionLocked(store, true), "lock C");
		check(!ic.DeleteSelection(store), "DeleteSelection refuses to delete locked C");
		check(ic.SetSelectionLocked(store, false), "unlock C");

		ic.SetSelection({ a, b, c }, &store);
		check(ic.AlignSelection(store, WbAlignOp::Top), "AlignSelection top");
		check(ic.DistributeSelection(store, WbDistributeAxis::Horizontal), "DistributeSelection horizontal");

		const std::size_t cutCount = ic.CutSelection(store);
		check(cutCount == 3 && ic.SelectedIds().empty(), "CutSelection removes unlocked selection");
		check(store.ActivePage()->objects.size() == 2, "only pasted copies remain after cut");

		// CancelActiveGesture rolls back live drag.
		ic.SelectSingle(pasted[0], &store);
		const float origTx = store.GetObjectOnActivePage(pasted[0])->transform.tx;
		const WbVec2 objCenter = store.GetObjectOnActivePage(pasted[0])->WorldBounds().Center();
		ic.OnPointerDown(store, { objCenter, 10.0, {} });
		ic.OnPointerMove(store, { objCenter + WbVec2{ 80.0f, 40.0f }, 10.1, {} });
		ic.CancelActiveGesture(store);
		check.Near(store.GetObjectOnActivePage(pasted[0])->transform.tx, origTx, 1e-3f,
			"CancelActiveGesture rolls back transform");
	}
}

int RunWbProInteractionTests()
{
	Checks check;
	TestViewport(check);
	TestMultiTouchPinchPan(check);
	TestHitTesting(check);
	TestSelectionMarqueeLassoAndDoubleClick(check);
	TestHandlesResizeAndRotationSnap(check);
	TestInfiniteCloneAndSnapGuides(check);
	TestClipboardGroupAndActions(check);
	if (check.failures == 0)
	{
		std::cout << "wb_pro_interaction_tests: ALL PASSED\n";
	}
	return check.failures;
}

#ifdef WB_PRO_STANDALONE_TEST
int main()
{
	return RunWbProInteractionTests() == 0 ? 0 : 1;
}
#endif
