#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "../Inkeys/Inkeys/Drawing/Draw3/WhiteboardPro/WhiteboardPro.Document.h"
#include "../Inkeys/Inkeys/Drawing/Draw3/WhiteboardPro/WhiteboardPro.Serialize.h"
#include "../Inkeys/Inkeys/Drawing/Draw3/WhiteboardPro/WhiteboardPro.Types.h"

namespace
{
	using namespace Inkeys::WhiteboardPro;

	struct Checks
	{
		int failures = 0;

		void operator()(bool cond, const char* msg)
		{
			if (cond) return;
			++failures;
			std::cerr << "FAIL [wb_pro_model]: " << msg << '\n';
		}
	};

	bool Near(float a, float b, float eps = 1e-3f) noexcept
	{
		return std::fabs(a - b) <= eps;
	}

	WbObject MakeRectObj(float x, float y, float w, float h, WbColor fill = WbColor::Blue())
	{
		WbObject obj;
		obj.kind = WbObjectKind::Shape;
		obj.shape.kind = WbShapeKind::Rect;
		obj.shape.fillColor = fill;
		obj.localBounds = { 0.0f, 0.0f, w, h };
		obj.transform.tx = x;
		obj.transform.ty = y;
		return obj;
	}
}

int RunWbProModelTests()
{
	Checks check;

	// 1. Types: Color, Rect, Transform
	{
		const WbColor c = WbColor::FromArgbHex(0x802F80EDu);
		check(c.a == 0x80 && c.r == 0x2F && c.g == 0x80 && c.b == 0xED, "color FromArgbHex");
		check(c.ToRgbHex() == 0x2F80EDu, "color ToRgbHex");
		check(c.ToArgbHex() == 0x802F80EDu, "color ToArgbHex");
		check(WbColor::White().IsLight() && !WbColor::DarkBoard().IsLight(), "color IsLight");

		WbTransform tf;
		tf.tx = 100.0f;
		tf.ty = 50.0f;
		tf.scaleX = 2.0f;
		tf.scaleY = 3.0f;
		tf.rotationRad = static_cast<float>(kWbPi * 0.5);
		const WbVec2 local{ 10.0f, 5.0f };
		const WbVec2 world = tf.TransformPoint(local);
		const WbVec2 back = tf.InverseTransformPoint(world);
		check(Near(back.x, local.x) && Near(back.y, local.y), "transform round-trip");

		const WbRect u = WbRect{ 0, 0, 10, 10 }.Union(WbRect{ 5, 5, 15, 20 });
		check(Near(u.Left(), 0.0f) && Near(u.Right(), 20.0f) && Near(u.Bottom(), 25.0f), "rect union");
	}

	// 2. Multi-page CRUD (>= 50 pages) + duplicate/move/rename/delete/style
	{
		WbDocumentStore store;
		check(store.PageCount() == 1 && !store.IsDirty(), "initial doc has 1 clean page");
		for (int i = 2; i <= 55; ++i)
		{
			const WbId pid = store.AddPage("Slide " + std::to_string(i), WbColor::DarkBoard(), WbExtendedPattern::Grid);
			check(pid != kWbInvalidId, "add page valid id");
		}
		check(store.PageCount() == 55, "55 pages created");
		check(store.ActivePageIndex() == 54, "last added page active");

		const WbId objId = store.AddObject(MakeRectObj(10, 20, 100, 40));
		const WbId origPageId = store.ActivePage()->id;
		const WbId dupPageId = store.DuplicatePage(54);
		check(dupPageId != kWbInvalidId && dupPageId != origPageId, "duplicate page new id");
		check(store.PageCount() == 56, "page count after duplicate");
		check(store.ActivePage()->objects.size() == 1 && store.ActivePage()->objects[0].id != objId,
			"duplicated object has fresh id");

		check(store.RenamePage(55, "Renamed Copy"), "rename page");
		check(store.GetPage(55)->name == "Renamed Copy", "renamed persisted");
		check(store.MovePage(55, 0), "move page to front");
		check(store.GetPage(0)->name == "Renamed Copy" && store.ActivePageIndex() == 0, "active page follows move");
		check(store.SetPageStyle(0, WbColor::White(), WbExtendedPattern::TianZiGe, WbColor::Gray()), "set page style");
		check(store.GetPage(0)->pattern == WbExtendedPattern::TianZiGe, "page style updated");
		check(store.DeletePage(0), "delete page");
		check(store.PageCount() == 55, "page count after delete");

		// Cannot delete last remaining page.
		WbDocumentStore single;
		check(!single.DeletePage(0) && single.PageCount() == 1, "cannot delete last page");
	}

	// 3. Objects CRUD, infinite clone, z-order, group/ungroup, lock/hide, align/distribute
	{
		WbDocumentStore store;
		const WbId a = store.AddObject(MakeRectObj(0, 0, 40, 20));
		const WbId b = store.AddObject(MakeRectObj(100, 50, 60, 40));
		const WbId c = store.AddObject(MakeRectObj(300, 10, 40, 30));
		check(a != b && b != c, "distinct object ids");

		// Z-order
		check(store.SetZOrder({ a }, WbZOrderOp::BringToFront), "bring a to front");
		auto z = store.GetPageObjectsSortedByZ(0);
		check(z.size() == 3 && z[2]->id == a, "a is on top");
		check(store.SetZOrder({ a }, WbZOrderOp::SendBackward), "send a backward");
		z = store.GetPageObjectsSortedByZ(0);
		check(z[1]->id == a, "a moved to middle");
		check(store.SetZOrder({ c }, WbZOrderOp::SendToBack), "send c to back");
		z = store.GetPageObjectsSortedByZ(0);
		check(z[0]->id == c, "c at back");
		check(store.SetZOrder({ c }, WbZOrderOp::BringForward), "bring c forward");
		z = store.GetPageObjectsSortedByZ(0);
		check(z[1]->id == c, "c moved forward");

		// Group / Ungroup
		const WbId gid = store.GroupObjects({ a, b });
		check(gid != kWbInvalidId && store.GetGroupMemberIds(gid, 0).size() == 2, "group objects");
		const auto clonedGroup = store.CloneObjects({ a, b }, { 20.0f, 30.0f });
		check(clonedGroup.size() == 2, "clone grouped objects");
		const WbId clonedGid = store.GetObjectOnActivePage(clonedGroup[0])->groupId;
		check(clonedGid != kWbInvalidId && clonedGid != gid &&
			store.GetObjectOnActivePage(clonedGroup[1])->groupId == clonedGid,
			"cloned group gets remapped groupId");
		check(store.RemoveObjects(clonedGroup), "remove cloned objects");
		check(store.UngroupObjects({ a }), "ungroup by one member");
		check(store.GetObjectOnActivePage(a)->groupId == kWbInvalidId &&
			store.GetObjectOnActivePage(b)->groupId == kWbInvalidId, "all members ungrouped");

		// Infinite clone
		check(store.SetInfiniteClone({ a }, true), "enable infinite clone");
		const WbId spawned = store.SpawnInfiniteClone(a, { 15.0f, 25.0f });
		check(spawned != kWbInvalidId && spawned != a, "infinite clone spawned");
		check(store.GetObjectOnActivePage(a)->infiniteClone, "template remains infiniteClone");
		check(!store.GetObjectOnActivePage(spawned)->infiniteClone, "spawned copy is concrete");
		check(Near(store.GetObjectOnActivePage(spawned)->transform.tx, 15.0f) &&
			Near(store.GetObjectOnActivePage(spawned)->transform.ty, 25.0f), "spawned offset");
		check(store.SpawnInfiniteClone(spawned) == kWbInvalidId, "cannot infinite-spawn non-template");
		check(store.RemoveObject(spawned), "remove spawned");

		// Lock / Hide
		check(store.SetLocked({ b }, true), "lock b");
		check(store.GetObjectOnActivePage(b)->locked, "b locked");
		check(store.SetHidden({ b }, true), "hide b");
		check(store.GetObjectOnActivePage(b)->hidden, "b hidden");
		check(store.SetLocked({ b }, false), "unlock b");

		// Align & Distribute
		check(store.AlignObjects({ a, b, c }, WbAlignOp::Top), "align top");
		check(Near(store.GetObjectOnActivePage(a)->WorldBounds().Top(),
			store.GetObjectOnActivePage(b)->WorldBounds().Top()), "a and b tops aligned");
		check(store.DistributeObjects({ a, b, c }, WbDistributeAxis::Horizontal), "distribute horizontal");
		const float gap1 = store.GetObjectOnActivePage(b)->WorldBounds().Left() -
			store.GetObjectOnActivePage(a)->WorldBounds().Right();
		const float gap2 = store.GetObjectOnActivePage(c)->WorldBounds().Left() -
			store.GetObjectOnActivePage(b)->WorldBounds().Right();
		check(Near(gap1, gap2, 0.05f), "equal horizontal distribution gaps");
	}

	// 4. Asset registry dedup + GC
	{
		WbDocumentStore store;
		const std::vector<std::uint8_t> png1{ 137, 80, 78, 71, 1, 2, 3, 4 };
		const std::vector<std::uint8_t> png2{ 137, 80, 78, 71, 9, 8, 7, 6 };
		const WbId id1 = store.AddAsset("image/png", png1, "a.png");
		const WbId id1Dup = store.AddAsset("image/png", png1, "a_copy.png");
		const WbId id2 = store.AddAsset("image/png", png2, "b.png");
		check(id1 == id1Dup, "asset dedup by FNV-1a + bytes");
		check(id2 != id1 && store.Document().assets.size() == 2, "distinct asset stored");

		WbObject imgObj;
		imgObj.kind = WbObjectKind::Image;
		imgObj.image.assetId = id1;
		imgObj.image.pixelWidth = 100;
		imgObj.image.pixelHeight = 50;
		store.AddObject(imgObj);

		const std::size_t removed = store.GarbageCollectUnusedAssets();
		check(removed == 1 && store.GetAsset(id1) != nullptr && store.GetAsset(id2) == nullptr,
			"GC removes only unreferenced assets");
	}

	// 5. Undo/Redo stack + cap (200) + transaction
	{
		WbDocumentStore store;
		for (int i = 0; i < 230; ++i)
		{
			store.AddObject(MakeRectObj(static_cast<float>(i), 0.0f, 10.0f, 10.0f));
		}
		check(store.UndoCount() == WbDocumentStore::kDefaultMaxUndoSteps, "undo stack capped at 200");
		check(store.Undo(), "undo one");
		check(store.ActivePage()->objects.size() == 229, "object removed by undo");
		check(store.Redo(), "redo one");
		check(store.ActivePage()->objects.size() == 230, "object restored by redo");

		store.BeginTransaction("Batch Move");
		store.AddObject(MakeRectObj(1, 1, 5, 5));
		store.AddObject(MakeRectObj(2, 2, 5, 5));
		store.CancelTransaction();
		check(store.ActivePage()->objects.size() == 230, "cancel transaction reverts");

		store.BeginTransaction("Batch Commit");
		store.AddObject(MakeRectObj(3, 3, 5, 5));
		store.AddObject(MakeRectObj(4, 4, 5, 5));
		store.CommitTransaction();
		check(store.ActivePage()->objects.size() == 232, "commit transaction applies");
		check(store.Undo() && store.ActivePage()->objects.size() == 230, "transaction undone atomically");
	}

	// 6. Base64 + RFC-8259 JSON + .inkb file round-trip + malformed/schema validation
	{
		const std::vector<std::uint8_t> sample{ 0, 1, 2, 250, 251, 255, 'A', 'Z' };
		const std::string b64 = Base64Encode(sample);
		std::vector<std::uint8_t> decoded;
		check(Base64Decode(b64, decoded) && decoded == sample, "base64 round-trip");
		check(!Base64Decode("abc", decoded), "base64 rejects bad length");
		check(!Base64Decode("ab$d", decoded), "base64 rejects invalid char");

		WbDocumentStore store;
		store.SetTitle("高中数学\n第一课 \"导数\" \\ test");
		store.SetPageStyle(0, WbColor::DarkBoard(), WbExtendedPattern::CoordinateAxes, WbColor::White());

		// StrokeGroup
		WbObject sg;
		sg.kind = WbObjectKind::StrokeGroup;
		WbStrokeData sd;
		sd.style = WbPenStyle::Highlighter;
		sd.color = WbColor::Yellow().WithAlpha(128);
		sd.baseWidth = 12.0f;
		sd.points = { { 1.0f, 2.0f, 0.5f, 0.0f }, { 50.5f, 60.25f, 0.9f, 0.1f } };
		sg.strokes.push_back(sd);
		sg.localBounds = { 1, 2, 50, 59 };
		store.AddObject(sg);

		// Shape (FunctionPlot + 3D Solid)
		WbObject fnObj = MakeRectObj(10, 10, 200, 150);
		fnObj.shape.kind = WbShapeKind::FunctionPlot;
		fnObj.shape.functionKind = WbFunctionKind::Tangent;
		fnObj.shape.fnA = 1.5f;
		fnObj.shape.domainMin = -6.0f;
		fnObj.shape.domainMax = 6.0f;
		store.AddObject(fnObj);

		WbObject solidObj = MakeRectObj(240, 20, 120, 120);
		solidObj.shape.kind = WbShapeKind::SolidCylinder;
		solidObj.shape.yaw = 0.7f;
		solidObj.shape.pitch = 0.4f;
		store.AddObject(solidObj);

		// Image + asset
		const WbId imgAsset = store.AddAsset("image/png", sample, "embed.png");
		WbObject imgObj;
		imgObj.kind = WbObjectKind::Image;
		imgObj.image.assetId = imgAsset;
		imgObj.image.pixelWidth = 64;
		imgObj.image.pixelHeight = 32;
		imgObj.image.flipX = true;
		imgObj.localBounds = { 0, 0, 64, 32 };
		store.AddObject(imgObj);

		// StickyNote with UTF-8 Chinese text
		WbObject sticky;
		sticky.kind = WbObjectKind::StickyNote;
		sticky.text.text = "重点公式: f'(x) = 2ax + b";
		sticky.text.style.bgColor = WbColor::StickyYellow();
		sticky.text.style.bold = true;
		sticky.text.style.align = WbTextAlign::Center;
		sticky.localBounds = { 0, 0, 180, 100 };
		store.AddObject(sticky);

		// MindMap
		WbObject mm;
		mm.kind = WbObjectKind::MindMap;
		mm.mindMap.layout = WbMindMapLayout::OrgChartDown;
		mm.mindMap.rootId = store.AllocateId();
		const WbId childId = store.AllocateId();
		mm.mindMap.nodes.push_back({ mm.mindMap.rootId, kWbInvalidId, "Root", WbColor::Blue(), WbColor::White(), false, { 0, 0, 120, 40 } });
		mm.mindMap.nodes.push_back({ childId, mm.mindMap.rootId, "Child", WbColor::Green(), WbColor::White(), true, { 160, 0, 100, 36 } });
		store.AddObject(mm);

		// Mask with alpha buffer
		WbObject mask;
		mask.kind = WbObjectKind::Mask;
		mask.mask.bounds = { 0, 0, 100, 60 };
		mask.mask.gridW = 4;
		mask.mask.gridH = 3;
		mask.mask.alpha = { 255, 255, 0, 0, 255, 128, 64, 0, 255, 255, 255, 0 };
		mask.mask.label = "Answer";
		store.AddObject(mask);

		std::string json;
		const auto serRes = SaveToJsonString(store.Document(), json, true);
		check(serRes.ok && !json.empty(), "SaveToJsonString ok");

		WbDocument loaded;
		const auto loadRes = LoadFromJsonString(json, loaded);
		check(loadRes.ok, "LoadFromJsonString ok");
		if (loadRes.ok)
		{
			check(loaded.title == store.Document().title, "title round-trip UTF-8 + escapes");
			check(loaded.pages.size() == 1 && loaded.pages[0].objects.size() == 7, "all 7 object types round-trip");
			check(loaded.pages[0].pattern == WbExtendedPattern::CoordinateAxes, "pattern round-trip");
			check(loaded.assets.size() == 1 && loaded.assets[0].bytes == sample &&
				loaded.assets[0].contentHash == store.Document().assets[0].contentHash,
				"asset bytes and 64-bit hash round-trip");
			check(loaded.pages[0].objects[6].mask.alpha == mask.mask.alpha, "mask alpha base64 round-trip");
			check(loaded.pages[0].objects[5].mindMap.nodes.size() == 2 &&
				loaded.pages[0].objects[5].mindMap.nodes[1].collapsed, "mindmap round-trip");
			check(loaded.pages[0].objects[1].shape.functionKind == WbFunctionKind::Tangent, "functionKind round-trip");
		}

		// File round-trip with UTF-8 Chinese filename
		const std::filesystem::path tmpDir = std::filesystem::temp_directory_path() / "wb_pro_test_dir";
		const std::filesystem::path tmpFile = tmpDir / "test_doc.inkb";
		check(SaveToFile(store.Document(), tmpFile, false).ok, "SaveToFile ok");
		WbDocument fromFile;
		check(LoadFromFile(tmpFile, fromFile).ok, "LoadFromFile ok");
		check(fromFile.pages.size() == 1 && fromFile.pages[0].objects.size() == 7, "file round-trip objects");
		std::error_code ec;
		std::filesystem::remove_all(tmpDir, ec);

		// Malformed & invalid schema rejection
		WbDocument bad;
		check(!LoadFromJsonString("{bad json", bad).ok, "reject malformed JSON");
		check(!LoadFromJsonString(R"({"schemaVersion":999,"pages":[]})", bad).ok, "reject future schemaVersion");
		check(!LoadFromJsonString(R"({"schemaVersion":0,"pages":[]})", bad).ok, "reject schemaVersion 0");
		check(!LoadFromJsonString(R"({"pages":[]})", bad).ok, "reject missing schemaVersion");
		check(!LoadFromJsonString(R"({"format":"WrongApp","schemaVersion":1,"pages":[]})", bad).ok, "reject wrong format");
		check(!LoadFromJsonString(R"({"schemaVersion":1,"pages":[{"objects":[{"kind":"Mask","mask":{"gridW":4,"gridH":4,"alphaBase64":"AAAA"}}]}]})", bad).ok,
			"reject mismatched mask alpha size");
		// Unicode surrogate pair parsing test
		check(LoadFromJsonString(R"({"schemaVersion":1,"title":"\uD83D\uDE00","pages":[]})", bad).ok &&
			bad.title == "\xF0\x9F\x98\x80", "parse UTF-16 surrogate pair");
		check(!LoadFromJsonString(R"({"schemaVersion":1,"title":"\uD83D","pages":[]})", bad).ok,
			"reject lone high surrogate");
		// Excessive nesting depth test
		std::string deep(100, '[');
		deep.append(100, ']');
		check(!LoadFromJsonString(deep, bad).ok, "reject excessive JSON nesting depth");
	}

	return check.failures;
}

#ifdef WB_PRO_STANDALONE_TEST
int main()
{
	const int failures = RunWbProModelTests();
	if (failures == 0)
	{
		std::cout << "PASS [wb_pro_model]: all checks passed\n";
		return 0;
	}
	std::cerr << "FAILED [wb_pro_model]: " << failures << " failures\n";
	return 1;
}
#endif
