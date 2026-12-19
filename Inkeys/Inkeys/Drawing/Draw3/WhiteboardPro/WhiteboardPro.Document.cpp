#include "WhiteboardPro.Document.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace Inkeys::WhiteboardPro
{
	namespace
	{
		bool ContainsId(const std::vector<WbId>& ids, WbId target) noexcept
		{
			return std::find(ids.begin(), ids.end(), target) != ids.end();
		}

		std::vector<WbId> DeduplicateIds(const std::vector<WbId>& ids)
		{
			std::vector<WbId> result;
			result.reserve(ids.size());
			std::unordered_set<WbId> seen;
			for (const WbId id : ids)
			{
				if (id == kWbInvalidId) continue;
				if (seen.insert(id).second)
				{
					result.push_back(id);
				}
			}
			return result;
		}
	}

	WbDocumentStore::WbDocumentStore()
	{
		doc_.schemaVersion = kWbSchemaVersion;
		doc_.title = "Untitled";
		doc_.activePageIndex = 0;
		doc_.nextId = 1;
		AddPage("Page 1", WbColor::White(), WbExtendedPattern::Blank, true);
		ClearHistory();
		ClearDirty();
	}

	WbDocumentStore::WbDocumentStore(WbDocument doc)
		: doc_(std::move(doc))
	{
		NormalizeAfterLoad();
	}

	void WbDocumentStore::ReplaceDocument(WbDocument doc, bool resetHistory)
	{
		if (inTransaction_)
		{
			inTransaction_ = false;
			transactionLabel_.clear();
			transactionBeforeTitle_.clear();
			transactionBeforePages_.clear();
		}
		doc_ = std::move(doc);
		NormalizeAfterLoad();
		if (resetHistory)
		{
			ClearHistory();
		}
		dirty_ = false;
	}

	void WbDocumentStore::NormalizeAfterLoad() noexcept
	{
		if (doc_.schemaVersion == 0)
		{
			doc_.schemaVersion = kWbSchemaVersion;
		}
		WbId maxId = 0;
		const auto trackId = [&maxId](WbId id) noexcept
		{
			if (id > maxId) maxId = id;
		};

		for (const auto& page : doc_.pages)
		{
			trackId(page.id);
			trackId(page.bgImageAssetId);
			for (const auto& obj : page.objects)
			{
				trackId(obj.id);
				trackId(obj.groupId);
				trackId(obj.parentId);
				trackId(obj.image.assetId);
				trackId(obj.mindMap.rootId);
				for (const auto& node : obj.mindMap.nodes)
				{
					trackId(node.id);
					trackId(node.parentId);
				}
			}
		}
		for (auto& asset : doc_.assets)
		{
			trackId(asset.id);
			if (asset.contentHash == 0 && !asset.bytes.empty())
			{
				asset.contentHash = ComputeFnv1a64(asset.bytes.data(), asset.bytes.size());
			}
		}

		if (maxId < (std::numeric_limits<WbId>::max)() && doc_.nextId <= maxId)
		{
			doc_.nextId = maxId + 1;
		}
		if (doc_.nextId == kWbInvalidId)
		{
			doc_.nextId = 1;
		}
		if (doc_.pages.empty())
		{
			doc_.activePageIndex = 0;
		}
		else if (doc_.activePageIndex >= doc_.pages.size())
		{
			doc_.activePageIndex = doc_.pages.size() - 1;
		}
	}

	WbId WbDocumentStore::AllocateId() noexcept
	{
		if (doc_.nextId == kWbInvalidId)
		{
			doc_.nextId = 1;
		}
		return doc_.nextId++;
	}

	void WbDocumentStore::SetTitle(std::string title, bool recordUndo)
	{
		if (doc_.title == title) return;
		const std::string beforeTitle = doc_.title;
		const std::size_t beforeActive = doc_.activePageIndex;
		std::vector<WbPage> beforePages;
		if (recordUndo && !inTransaction_)
		{
			beforePages = doc_.pages;
		}
		doc_.title = std::move(title);
		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPagesSnapshot("Rename Document", std::move(beforeTitle), beforeActive, std::move(beforePages));
		}
	}

	bool WbDocumentStore::SetActivePageIndex(std::size_t index) noexcept
	{
		if (index >= doc_.pages.size()) return false;
		doc_.activePageIndex = index;
		return true;
	}

	WbPage* WbDocumentStore::ActivePage() noexcept
	{
		if (doc_.pages.empty() || doc_.activePageIndex >= doc_.pages.size()) return nullptr;
		return &doc_.pages[doc_.activePageIndex];
	}

	const WbPage* WbDocumentStore::ActivePage() const noexcept
	{
		if (doc_.pages.empty() || doc_.activePageIndex >= doc_.pages.size()) return nullptr;
		return &doc_.pages[doc_.activePageIndex];
	}

	WbPage* WbDocumentStore::GetPage(std::size_t index) noexcept
	{
		return index < doc_.pages.size() ? &doc_.pages[index] : nullptr;
	}

	const WbPage* WbDocumentStore::GetPage(std::size_t index) const noexcept
	{
		return index < doc_.pages.size() ? &doc_.pages[index] : nullptr;
	}

	WbPage* WbDocumentStore::FindPageById(WbId pageId) noexcept
	{
		for (auto& page : doc_.pages)
		{
			if (page.id == pageId) return &page;
		}
		return nullptr;
	}

	const WbPage* WbDocumentStore::FindPageById(WbId pageId) const noexcept
	{
		for (const auto& page : doc_.pages)
		{
			if (page.id == pageId) return &page;
		}
		return nullptr;
	}

	std::string WbDocumentStore::MakeDefaultPageName(std::size_t oneBasedIndex) const
	{
		return "Page " + std::to_string(oneBasedIndex);
	}

	WbId WbDocumentStore::AddPage(
		std::string name,
		WbColor bgColor,
		WbExtendedPattern pattern,
		bool makeActive)
	{
		return InsertPage(doc_.pages.size(), std::move(name), bgColor, pattern, makeActive);
	}

	WbId WbDocumentStore::InsertPage(
		std::size_t index,
		std::string name,
		WbColor bgColor,
		WbExtendedPattern pattern,
		bool makeActive)
	{
		if (index > doc_.pages.size())
		{
			index = doc_.pages.size();
		}

		const std::string beforeTitle = doc_.title;
		const std::size_t beforeActive = doc_.activePageIndex;
		std::vector<WbPage> beforePages;
		if (!inTransaction_)
		{
			beforePages = doc_.pages;
		}

		WbPage page;
		page.id = AllocateId();
		page.name = name.empty() ? MakeDefaultPageName(doc_.pages.size() + 1) : std::move(name);
		page.bgColor = bgColor;
		page.pattern = pattern;
		page.patternColor = bgColor.IsLight()
			? WbColor::FromRgba(0, 0, 0, 46)
			: WbColor::FromRgba(255, 255, 255, 56);
		page.zoom = 1.0f;

		const WbId newId = page.id;
		const bool hadPages = !doc_.pages.empty();
		doc_.pages.insert(doc_.pages.begin() + static_cast<std::ptrdiff_t>(index), std::move(page));
		if (makeActive || !hadPages)
		{
			doc_.activePageIndex = index;
		}
		else if (index <= doc_.activePageIndex)
		{
			++doc_.activePageIndex;
		}

		dirty_ = true;
		if (!inTransaction_)
		{
			PushPagesSnapshot("Add Page", beforeTitle, beforeActive, std::move(beforePages));
		}
		return newId;
	}

	WbId WbDocumentStore::DuplicatePage(std::size_t index, bool makeActive)
	{
		if (index >= doc_.pages.size()) return kWbInvalidId;

		const std::string beforeTitle = doc_.title;
		const std::size_t beforeActive = doc_.activePageIndex;
		std::vector<WbPage> beforePages;
		if (!inTransaction_)
		{
			beforePages = doc_.pages;
		}

		const WbPage& src = doc_.pages[index];
		WbPage copy = src;
		copy.id = AllocateId();
		copy.name = src.name.empty() ? MakeDefaultPageName(doc_.pages.size() + 1) : (src.name + " Copy");

		std::unordered_map<WbId, WbId> objIdMap;
		std::unordered_map<WbId, WbId> groupIdMap;
		objIdMap.reserve(copy.objects.size());

		for (auto& obj : copy.objects)
		{
			const WbId oldId = obj.id;
			const WbId newObjId = AllocateId();
			objIdMap.emplace(oldId, newObjId);
			obj.id = newObjId;

			if (obj.groupId != kWbInvalidId)
			{
				auto it = groupIdMap.find(obj.groupId);
				if (it == groupIdMap.end())
				{
					it = groupIdMap.emplace(obj.groupId, AllocateId()).first;
				}
				obj.groupId = it->second;
			}

			if (!obj.mindMap.nodes.empty())
			{
				std::unordered_map<WbId, WbId> nodeIdMap;
				nodeIdMap.reserve(obj.mindMap.nodes.size());
				for (const auto& node : obj.mindMap.nodes)
				{
					nodeIdMap.emplace(node.id, AllocateId());
				}
				if (const auto rootIt = nodeIdMap.find(obj.mindMap.rootId); rootIt != nodeIdMap.end())
				{
					obj.mindMap.rootId = rootIt->second;
				}
				for (auto& node : obj.mindMap.nodes)
				{
					if (const auto idIt = nodeIdMap.find(node.id); idIt != nodeIdMap.end())
					{
						node.id = idIt->second;
					}
					if (node.parentId != kWbInvalidId)
					{
						const auto pIt = nodeIdMap.find(node.parentId);
						node.parentId = (pIt != nodeIdMap.end()) ? pIt->second : kWbInvalidId;
					}
				}
			}
		}

		for (auto& obj : copy.objects)
		{
			if (obj.parentId != kWbInvalidId)
			{
				const auto pIt = objIdMap.find(obj.parentId);
				obj.parentId = (pIt != objIdMap.end()) ? pIt->second : kWbInvalidId;
			}
		}

		const std::size_t insertPos = index + 1;
		const WbId newPageId = copy.id;
		doc_.pages.insert(doc_.pages.begin() + static_cast<std::ptrdiff_t>(insertPos), std::move(copy));
		if (makeActive)
		{
			doc_.activePageIndex = insertPos;
		}
		else if (insertPos <= doc_.activePageIndex)
		{
			++doc_.activePageIndex;
		}

		dirty_ = true;
		if (!inTransaction_)
		{
			PushPagesSnapshot("Duplicate Page", beforeTitle, beforeActive, std::move(beforePages));
		}
		return newPageId;
	}

	bool WbDocumentStore::DeletePage(std::size_t index)
	{
		if (index >= doc_.pages.size() || doc_.pages.size() <= 1) return false;

		const std::string beforeTitle = doc_.title;
		const std::size_t beforeActive = doc_.activePageIndex;
		std::vector<WbPage> beforePages;
		if (!inTransaction_)
		{
			beforePages = doc_.pages;
		}

		doc_.pages.erase(doc_.pages.begin() + static_cast<std::ptrdiff_t>(index));
		if (doc_.activePageIndex >= doc_.pages.size())
		{
			doc_.activePageIndex = doc_.pages.size() - 1;
		}
		else if (index < doc_.activePageIndex)
		{
			--doc_.activePageIndex;
		}

		dirty_ = true;
		if (!inTransaction_)
		{
			PushPagesSnapshot("Delete Page", beforeTitle, beforeActive, std::move(beforePages));
		}
		return true;
	}

	bool WbDocumentStore::MovePage(std::size_t fromIndex, std::size_t toIndex)
	{
		if (fromIndex >= doc_.pages.size() || toIndex >= doc_.pages.size() || fromIndex == toIndex)
		{
			return false;
		}

		const std::string beforeTitle = doc_.title;
		const std::size_t beforeActive = doc_.activePageIndex;
		std::vector<WbPage> beforePages;
		if (!inTransaction_)
		{
			beforePages = doc_.pages;
		}

		const WbId activeId = doc_.pages[doc_.activePageIndex].id;
		WbPage moved = std::move(doc_.pages[fromIndex]);
		doc_.pages.erase(doc_.pages.begin() + static_cast<std::ptrdiff_t>(fromIndex));
		doc_.pages.insert(doc_.pages.begin() + static_cast<std::ptrdiff_t>(toIndex), std::move(moved));

		for (std::size_t i = 0; i < doc_.pages.size(); ++i)
		{
			if (doc_.pages[i].id == activeId)
			{
				doc_.activePageIndex = i;
				break;
			}
		}

		dirty_ = true;
		if (!inTransaction_)
		{
			PushPagesSnapshot("Move Page", beforeTitle, beforeActive, std::move(beforePages));
		}
		return true;
	}

	bool WbDocumentStore::RenamePage(std::size_t index, std::string newName)
	{
		WbPage* page = GetPage(index);
		if (!page || page->name == newName) return false;

		const std::string beforeTitle = doc_.title;
		const std::size_t beforeActive = doc_.activePageIndex;
		std::vector<WbPage> beforePages;
		if (!inTransaction_)
		{
			beforePages = doc_.pages;
		}

		page->name = std::move(newName);
		dirty_ = true;
		if (!inTransaction_)
		{
			PushPagesSnapshot("Rename Page", beforeTitle, beforeActive, std::move(beforePages));
		}
		return true;
	}

	bool WbDocumentStore::SetPageStyle(
		std::size_t index,
		WbColor bgColor,
		WbExtendedPattern pattern,
		WbColor patternColor)
	{
		WbPage* page = GetPage(index);
		if (!page) return false;
		if (page->bgColor == bgColor && page->pattern == pattern && page->patternColor == patternColor)
		{
			return false;
		}

		const std::string beforeTitle = doc_.title;
		const std::size_t beforeActive = doc_.activePageIndex;
		std::vector<WbPage> beforePages;
		if (!inTransaction_)
		{
			beforePages = doc_.pages;
		}

		page->bgColor = bgColor;
		page->pattern = pattern;
		page->patternColor = patternColor;
		dirty_ = true;
		if (!inTransaction_)
		{
			PushPagesSnapshot("Change Page Style", beforeTitle, beforeActive, std::move(beforePages));
		}
		return true;
	}

	bool WbDocumentStore::SetPageBackgroundImage(std::size_t index, WbId assetId, float opacity)
	{
		WbPage* page = GetPage(index);
		if (!page) return false;
		const float clamped = std::clamp(opacity, 0.0f, 1.0f);
		if (page->bgImageAssetId == assetId && page->bgImageOpacity == clamped)
		{
			return false;
		}

		const std::string beforeTitle = doc_.title;
		const std::size_t beforeActive = doc_.activePageIndex;
		std::vector<WbPage> beforePages;
		if (!inTransaction_)
		{
			beforePages = doc_.pages;
		}

		page->bgImageAssetId = assetId;
		page->bgImageOpacity = clamped;
		dirty_ = true;
		if (!inTransaction_)
		{
			PushPagesSnapshot("Set Page Background", beforeTitle, beforeActive, std::move(beforePages));
		}
		return true;
	}

	bool WbDocumentStore::SetPageViewport(
		std::size_t index,
		double viewportX,
		double viewportY,
		float zoom) noexcept
	{
		WbPage* page = GetPage(index);
		if (!page) return false;
		page->viewportX = viewportX;
		page->viewportY = viewportY;
		page->zoom = std::clamp(zoom, 0.1f, 8.0f);
		return true;
	}

	WbObject* WbDocumentStore::GetObject(WbId id, std::size_t pageIndex) noexcept
	{
		WbPage* page = GetPage(pageIndex);
		if (!page || id == kWbInvalidId) return nullptr;
		for (auto& obj : page->objects)
		{
			if (obj.id == id) return &obj;
		}
		return nullptr;
	}

	const WbObject* WbDocumentStore::GetObject(WbId id, std::size_t pageIndex) const noexcept
	{
		const WbPage* page = GetPage(pageIndex);
		if (!page || id == kWbInvalidId) return nullptr;
		for (const auto& obj : page->objects)
		{
			if (obj.id == id) return &obj;
		}
		return nullptr;
	}

	WbObject* WbDocumentStore::GetObjectOnActivePage(WbId id) noexcept
	{
		return GetObject(id, doc_.activePageIndex);
	}

	const WbObject* WbDocumentStore::GetObjectOnActivePage(WbId id) const noexcept
	{
		return GetObject(id, doc_.activePageIndex);
	}

	WbObject* WbDocumentStore::FindObject(WbId id, std::size_t* outPageIndex) noexcept
	{
		if (id == kWbInvalidId) return nullptr;
		for (std::size_t p = 0; p < doc_.pages.size(); ++p)
		{
			for (auto& obj : doc_.pages[p].objects)
			{
				if (obj.id == id)
				{
					if (outPageIndex) *outPageIndex = p;
					return &obj;
				}
			}
		}
		return nullptr;
	}

	const WbObject* WbDocumentStore::FindObject(WbId id, std::size_t* outPageIndex) const noexcept
	{
		if (id == kWbInvalidId) return nullptr;
		for (std::size_t p = 0; p < doc_.pages.size(); ++p)
		{
			for (const auto& obj : doc_.pages[p].objects)
			{
				if (obj.id == id)
				{
					if (outPageIndex) *outPageIndex = p;
					return &obj;
				}
			}
		}
		return nullptr;
	}

	std::vector<const WbObject*> WbDocumentStore::GetPageObjectsSortedByZ(std::size_t pageIndex) const
	{
		std::vector<const WbObject*> result;
		const WbPage* page = GetPage(pageIndex);
		if (!page) return result;
		std::vector<std::size_t> order(page->objects.size());
		std::iota(order.begin(), order.end(), 0);
		std::stable_sort(order.begin(), order.end(), [page](std::size_t a, std::size_t b) noexcept
		{
			return page->objects[a].zOrder < page->objects[b].zOrder;
		});
		result.reserve(order.size());
		for (const std::size_t idx : order)
		{
			result.push_back(&page->objects[idx]);
		}
		return result;
	}

	std::vector<WbId> WbDocumentStore::GetGroupMemberIds(WbId groupId, std::size_t pageIndex) const
	{
		std::vector<WbId> members;
		const WbPage* page = GetPage(pageIndex);
		if (!page || groupId == kWbInvalidId) return members;
		for (const auto& obj : page->objects)
		{
			if (obj.groupId == groupId)
			{
				members.push_back(obj.id);
			}
		}
		return members;
	}

	std::int32_t WbDocumentStore::NextZOrder(const WbPage& page) const noexcept
	{
		if (page.objects.empty()) return 0;
		std::int32_t maxZ = page.objects.front().zOrder;
		for (const auto& obj : page.objects)
		{
			if (obj.zOrder > maxZ) maxZ = obj.zOrder;
		}
		return (maxZ < (std::numeric_limits<std::int32_t>::max)()) ? (maxZ + 1) : maxZ;
	}

	void WbDocumentStore::NormalizePageZOrders(WbPage& page) noexcept
	{
		std::vector<std::size_t> indices(page.objects.size());
		std::iota(indices.begin(), indices.end(), 0);
		std::stable_sort(indices.begin(), indices.end(), [&page](std::size_t a, std::size_t b) noexcept
		{
			return page.objects[a].zOrder < page.objects[b].zOrder;
		});
		std::vector<WbObject> sorted;
		sorted.reserve(page.objects.size());
		for (std::size_t i = 0; i < indices.size(); ++i)
		{
			sorted.push_back(std::move(page.objects[indices[i]]));
			sorted.back().zOrder = static_cast<std::int32_t>(i);
		}
		page.objects = std::move(sorted);
	}

	WbId WbDocumentStore::AddObject(WbObject obj, bool recordUndo)
	{
		return AddObjectToPage(doc_.activePageIndex, std::move(obj), recordUndo);
	}

	WbId WbDocumentStore::AddObjectToPage(std::size_t pageIndex, WbObject obj, bool recordUndo)
	{
		WbPage* page = GetPage(pageIndex);
		if (!page) return kWbInvalidId;

		if (obj.id == kWbInvalidId)
		{
			obj.id = AllocateId();
		}
		else if (obj.id >= doc_.nextId && obj.id < (std::numeric_limits<WbId>::max)())
		{
			doc_.nextId = obj.id + 1;
		}

		if (obj.zOrder == 0)
		{
			obj.zOrder = NextZOrder(*page);
		}

		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		const WbId newId = obj.id;
		const WbId pageId = page->id;
		page->objects.push_back(std::move(obj));
		dirty_ = true;

		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta("Add Object", pageId, std::move(beforeObjects), page->objects);
		}
		return newId;
	}

	bool WbDocumentStore::RemoveObject(WbId id, bool recordUndo)
	{
		return RemoveObjectFromPage(doc_.activePageIndex, id, recordUndo);
	}

	bool WbDocumentStore::RemoveObjects(const std::vector<WbId>& ids, bool recordUndo)
	{
		WbPage* page = ActivePage();
		if (!page || ids.empty()) return false;
		const auto uniqueIds = DeduplicateIds(ids);
		if (uniqueIds.empty()) return false;

		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		const std::size_t oldCount = page->objects.size();
		std::erase_if(page->objects, [&uniqueIds](const WbObject& obj) noexcept
		{
			return ContainsId(uniqueIds, obj.id);
		});
		if (page->objects.size() == oldCount) return false;

		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta("Delete Objects", page->id, std::move(beforeObjects), page->objects);
		}
		return true;
	}

	bool WbDocumentStore::RemoveObjectFromPage(std::size_t pageIndex, WbId id, bool recordUndo)
	{
		WbPage* page = GetPage(pageIndex);
		if (!page || id == kWbInvalidId) return false;

		const auto it = std::find_if(page->objects.begin(), page->objects.end(), [id](const WbObject& obj) noexcept
		{
			return obj.id == id;
		});
		if (it == page->objects.end()) return false;

		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		page->objects.erase(it);
		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta("Delete Object", page->id, std::move(beforeObjects), page->objects);
		}
		return true;
	}

	bool WbDocumentStore::ReplaceObject(const WbObject& obj, bool recordUndo)
	{
		std::size_t pageIndex = 0;
		WbObject* existing = FindObject(obj.id, &pageIndex);
		if (!existing) return false;
		if (*existing == obj) return false;

		WbPage* page = GetPage(pageIndex);
		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		*existing = obj;
		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta("Edit Object", page->id, std::move(beforeObjects), page->objects);
		}
		return true;
	}

	bool WbDocumentStore::ReplaceObjects(const std::vector<WbObject>& objs, bool recordUndo)
	{
		WbPage* page = ActivePage();
		if (!page || objs.empty()) return false;

		bool changed = false;
		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		for (const auto& updated : objs)
		{
			for (auto& existing : page->objects)
			{
				if (existing.id == updated.id)
				{
					if (existing != updated)
					{
						existing = updated;
						changed = true;
					}
					break;
				}
			}
		}

		if (!changed) return false;
		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta("Edit Objects", page->id, std::move(beforeObjects), page->objects);
		}
		return true;
	}

	bool WbDocumentStore::ClearActivePage(bool recordUndo)
	{
		WbPage* page = ActivePage();
		if (!page || page->objects.empty()) return false;

		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		page->objects.clear();
		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta("Clear Page", page->id, std::move(beforeObjects), page->objects);
		}
		return true;
	}

	WbObject WbDocumentStore::DeepCloneObject(
		const WbObject& src,
		WbVec2 offset,
		bool clearInfiniteClone) noexcept
	{
		WbObject copy = src;
		copy.id = AllocateId();
		copy.transform.tx += offset.x;
		copy.transform.ty += offset.y;
		if (clearInfiniteClone)
		{
			copy.infiniteClone = false;
			copy.locked = false;
		}

		if (!copy.mindMap.nodes.empty())
		{
			std::unordered_map<WbId, WbId> nodeIdMap;
			nodeIdMap.reserve(copy.mindMap.nodes.size());
			for (const auto& node : copy.mindMap.nodes)
			{
				nodeIdMap.emplace(node.id, AllocateId());
			}
			if (const auto rIt = nodeIdMap.find(copy.mindMap.rootId); rIt != nodeIdMap.end())
			{
				copy.mindMap.rootId = rIt->second;
			}
			for (auto& node : copy.mindMap.nodes)
			{
				if (const auto idIt = nodeIdMap.find(node.id); idIt != nodeIdMap.end())
				{
					node.id = idIt->second;
				}
				if (node.parentId != kWbInvalidId)
				{
					const auto pIt = nodeIdMap.find(node.parentId);
					node.parentId = (pIt != nodeIdMap.end()) ? pIt->second : kWbInvalidId;
				}
			}
		}
		return copy;
	}

	WbId WbDocumentStore::CloneObject(
		WbId sourceId,
		WbVec2 offset,
		bool clearInfiniteClone,
		bool recordUndo)
	{
		const auto cloned = CloneObjects({ sourceId }, offset, clearInfiniteClone, recordUndo);
		return cloned.empty() ? kWbInvalidId : cloned.front();
	}

	std::vector<WbId> WbDocumentStore::CloneObjects(
		const std::vector<WbId>& sourceIds,
		WbVec2 offset,
		bool clearInfiniteClone,
		bool recordUndo)
	{
		std::vector<WbId> newIds;
		WbPage* page = ActivePage();
		if (!page || sourceIds.empty()) return newIds;

		const auto uniqueIds = DeduplicateIds(sourceIds);
		std::vector<std::size_t> sourceIndices;
		for (std::size_t i = 0; i < page->objects.size(); ++i)
		{
			if (ContainsId(uniqueIds, page->objects[i].id))
			{
				sourceIndices.push_back(i);
			}
		}
		if (sourceIndices.empty()) return newIds;

		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		// Count occurrences of groupIds inside the cloned subset so groups with >=2 cloned members stay grouped.
		std::unordered_map<WbId, std::size_t> groupCounts;
		std::unordered_set<WbId> clonedSourceIdSet;
		for (const std::size_t idx : sourceIndices)
		{
			const WbObject& src = page->objects[idx];
			clonedSourceIdSet.insert(src.id);
			if (src.groupId != kWbInvalidId)
			{
				++groupCounts[src.groupId];
			}
		}

		std::unordered_map<WbId, WbId> groupRemap;
		std::unordered_map<WbId, WbId> parentRemap;
		std::int32_t nextZ = NextZOrder(*page);

		std::vector<WbObject> copies;
		copies.reserve(sourceIndices.size());
		newIds.reserve(sourceIndices.size());

		for (const std::size_t idx : sourceIndices)
		{
			const WbObject& src = page->objects[idx];
			WbObject copy = DeepCloneObject(src, offset, clearInfiniteClone);
			copy.zOrder = nextZ++;
			parentRemap.emplace(src.id, copy.id);

			if (src.groupId != kWbInvalidId && groupCounts[src.groupId] >= 2)
			{
				auto gIt = groupRemap.find(src.groupId);
				if (gIt == groupRemap.end())
				{
					gIt = groupRemap.emplace(src.groupId, AllocateId()).first;
				}
				copy.groupId = gIt->second;
			}
			else
			{
				copy.groupId = kWbInvalidId;
			}

			newIds.push_back(copy.id);
			copies.push_back(std::move(copy));
		}

		for (auto& copy : copies)
		{
			if (copy.parentId != kWbInvalidId)
			{
				const auto pIt = parentRemap.find(copy.parentId);
				copy.parentId = (pIt != parentRemap.end()) ? pIt->second : kWbInvalidId;
			}
			page->objects.push_back(std::move(copy));
		}

		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta("Clone Objects", page->id, std::move(beforeObjects), page->objects);
		}
		return newIds;
	}

	WbId WbDocumentStore::SpawnInfiniteClone(WbId templateId, WbVec2 offset, bool recordUndo)
	{
		WbPage* page = ActivePage();
		if (!page || templateId == kWbInvalidId) return kWbInvalidId;

		const WbObject* tmpl = GetObjectOnActivePage(templateId);
		if (!tmpl || !tmpl->infiniteClone) return kWbInvalidId;

		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		WbObject spawned = DeepCloneObject(*tmpl, offset, true);
		spawned.groupId = kWbInvalidId;
		spawned.parentId = kWbInvalidId;
		spawned.infiniteClone = false;
		spawned.locked = false;
		spawned.zOrder = NextZOrder(*page);

		const WbId spawnedId = spawned.id;
		const WbId pageId = page->id;
		page->objects.push_back(std::move(spawned));
		dirty_ = true;

		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta("Infinite Clone", pageId, std::move(beforeObjects), page->objects);
		}
		return spawnedId;
	}

	bool WbDocumentStore::SetZOrder(const std::vector<WbId>& ids, WbZOrderOp op, bool recordUndo)
	{
		WbPage* page = ActivePage();
		if (!page || ids.empty() || page->objects.size() < 2) return false;

		const auto uniqueIds = DeduplicateIds(ids);
		if (uniqueIds.empty()) return false;

		std::vector<WbObject> beforeObjects = page->objects;
		NormalizePageZOrders(*page);

		const std::size_t n = page->objects.size();
		const auto isSelected = [&uniqueIds](const WbObject& o) noexcept
		{
			return ContainsId(uniqueIds, o.id);
		};

		std::vector<WbObject> reordered;
		reordered.reserve(n);

		switch (op)
		{
		case WbZOrderOp::BringToFront:
			for (const auto& o : page->objects)
			{
				if (!isSelected(o)) reordered.push_back(o);
			}
			for (const auto& o : page->objects)
			{
				if (isSelected(o)) reordered.push_back(o);
			}
			page->objects = std::move(reordered);
			break;

		case WbZOrderOp::SendToBack:
			for (const auto& o : page->objects)
			{
				if (isSelected(o)) reordered.push_back(o);
			}
			for (const auto& o : page->objects)
			{
				if (!isSelected(o)) reordered.push_back(o);
			}
			page->objects = std::move(reordered);
			break;

		case WbZOrderOp::BringForward:
			for (std::size_t i = n - 1; i > 0; --i)
			{
				if (isSelected(page->objects[i - 1]) && !isSelected(page->objects[i]))
				{
					std::swap(page->objects[i - 1], page->objects[i]);
				}
			}
			break;

		case WbZOrderOp::SendBackward:
			for (std::size_t i = 1; i < n; ++i)
			{
				if (isSelected(page->objects[i]) && !isSelected(page->objects[i - 1]))
				{
					std::swap(page->objects[i], page->objects[i - 1]);
				}
			}
			break;
		}

		for (std::size_t i = 0; i < page->objects.size(); ++i)
		{
			page->objects[i].zOrder = static_cast<std::int32_t>(i);
		}

		bool orderChanged = (page->objects.size() != beforeObjects.size());
		if (!orderChanged)
		{
			for (std::size_t i = 0; i < page->objects.size(); ++i)
			{
				if (page->objects[i].id != beforeObjects[i].id ||
					page->objects[i].zOrder != beforeObjects[i].zOrder)
				{
					orderChanged = true;
					break;
				}
			}
		}

		if (!orderChanged)
		{
			page->objects = std::move(beforeObjects);
			return false;
		}

		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta("Reorder Objects", page->id, std::move(beforeObjects), page->objects);
		}
		return true;
	}

	WbId WbDocumentStore::GroupObjects(const std::vector<WbId>& ids, bool recordUndo)
	{
		WbPage* page = ActivePage();
		if (!page) return kWbInvalidId;
		const auto uniqueIds = DeduplicateIds(ids);

		std::vector<WbObject*> targets;
		for (auto& obj : page->objects)
		{
			if (ContainsId(uniqueIds, obj.id) && !obj.locked)
			{
				targets.push_back(&obj);
			}
		}
		if (targets.size() < 2) return kWbInvalidId;

		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		const WbId newGroupId = AllocateId();
		for (WbObject* obj : targets)
		{
			obj->groupId = newGroupId;
		}

		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta("Group Objects", page->id, std::move(beforeObjects), page->objects);
		}
		return newGroupId;
	}

	bool WbDocumentStore::UngroupObjects(const std::vector<WbId>& ids, bool recordUndo)
	{
		WbPage* page = ActivePage();
		if (!page || ids.empty()) return false;
		const auto uniqueIds = DeduplicateIds(ids);

		std::unordered_set<WbId> groupIds;
		for (const auto& obj : page->objects)
		{
			if (ContainsId(uniqueIds, obj.id) && obj.groupId != kWbInvalidId)
			{
				groupIds.insert(obj.groupId);
			}
		}
		if (groupIds.empty()) return false;

		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		bool changed = false;
		for (auto& obj : page->objects)
		{
			if (obj.groupId != kWbInvalidId && groupIds.contains(obj.groupId))
			{
				obj.groupId = kWbInvalidId;
				changed = true;
			}
		}
		if (!changed) return false;

		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta("Ungroup Objects", page->id, std::move(beforeObjects), page->objects);
		}
		return true;
	}

	bool WbDocumentStore::SetLocked(const std::vector<WbId>& ids, bool locked, bool recordUndo)
	{
		WbPage* page = ActivePage();
		if (!page || ids.empty()) return false;
		const auto uniqueIds = DeduplicateIds(ids);

		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		bool changed = false;
		for (auto& obj : page->objects)
		{
			if (ContainsId(uniqueIds, obj.id) && obj.locked != locked)
			{
				obj.locked = locked;
				changed = true;
			}
		}
		if (!changed) return false;

		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta(locked ? "Lock Objects" : "Unlock Objects", page->id, std::move(beforeObjects), page->objects);
		}
		return true;
	}

	bool WbDocumentStore::SetHidden(const std::vector<WbId>& ids, bool hidden, bool recordUndo)
	{
		WbPage* page = ActivePage();
		if (!page || ids.empty()) return false;
		const auto uniqueIds = DeduplicateIds(ids);

		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		bool changed = false;
		for (auto& obj : page->objects)
		{
			if (ContainsId(uniqueIds, obj.id) && obj.hidden != hidden)
			{
				obj.hidden = hidden;
				changed = true;
			}
		}
		if (!changed) return false;

		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta(hidden ? "Hide Objects" : "Show Objects", page->id, std::move(beforeObjects), page->objects);
		}
		return true;
	}

	bool WbDocumentStore::SetInfiniteClone(const std::vector<WbId>& ids, bool enabled, bool recordUndo)
	{
		WbPage* page = ActivePage();
		if (!page || ids.empty()) return false;
		const auto uniqueIds = DeduplicateIds(ids);

		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		bool changed = false;
		for (auto& obj : page->objects)
		{
			if (ContainsId(uniqueIds, obj.id) && obj.infiniteClone != enabled)
			{
				obj.infiniteClone = enabled;
				changed = true;
			}
		}
		if (!changed) return false;

		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta(
				enabled ? "Enable Infinite Clone" : "Disable Infinite Clone",
				page->id,
				std::move(beforeObjects),
				page->objects);
		}
		return true;
	}

	bool WbDocumentStore::AlignObjects(const std::vector<WbId>& ids, WbAlignOp op, bool recordUndo)
	{
		WbPage* page = ActivePage();
		if (!page) return false;
		const auto uniqueIds = DeduplicateIds(ids);

		std::vector<std::size_t> targets;
		for (std::size_t i = 0; i < page->objects.size(); ++i)
		{
			if (ContainsId(uniqueIds, page->objects[i].id) && !page->objects[i].locked)
			{
				targets.push_back(i);
			}
		}
		if (targets.size() < 2) return false;

		WbRect ref = page->objects[targets[0]].WorldBounds();
		for (std::size_t k = 1; k < targets.size(); ++k)
		{
			ref = ref.Union(page->objects[targets[k]].WorldBounds());
		}

		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		bool changed = false;
		for (const std::size_t idx : targets)
		{
			WbObject& obj = page->objects[idx];
			const WbRect wb = obj.WorldBounds();
			float dx = 0.0f;
			float dy = 0.0f;
			switch (op)
			{
			case WbAlignOp::Left: dx = ref.Left() - wb.Left(); break;
			case WbAlignOp::CenterX: dx = ref.CenterX() - wb.CenterX(); break;
			case WbAlignOp::Right: dx = ref.Right() - wb.Right(); break;
			case WbAlignOp::Top: dy = ref.Top() - wb.Top(); break;
			case WbAlignOp::CenterY: dy = ref.CenterY() - wb.CenterY(); break;
			case WbAlignOp::Bottom: dy = ref.Bottom() - wb.Bottom(); break;
			}
			if (std::fabs(dx) > 1e-4f || std::fabs(dy) > 1e-4f)
			{
				obj.transform.tx += dx;
				obj.transform.ty += dy;
				changed = true;
			}
		}

		if (!changed) return false;
		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta("Align Objects", page->id, std::move(beforeObjects), page->objects);
		}
		return true;
	}

	bool WbDocumentStore::DistributeObjects(const std::vector<WbId>& ids, WbDistributeAxis axis, bool recordUndo)
	{
		WbPage* page = ActivePage();
		if (!page) return false;
		const auto uniqueIds = DeduplicateIds(ids);

		struct Item
		{
			std::size_t idx = 0;
			WbRect bounds{};
		};
		std::vector<Item> items;
		for (std::size_t i = 0; i < page->objects.size(); ++i)
		{
			if (ContainsId(uniqueIds, page->objects[i].id) && !page->objects[i].locked)
			{
				items.push_back({ i, page->objects[i].WorldBounds() });
			}
		}
		if (items.size() < 3) return false;

		std::sort(items.begin(), items.end(), [axis](const Item& a, const Item& b) noexcept
		{
			return axis == WbDistributeAxis::Horizontal
				? a.bounds.CenterX() < b.bounds.CenterX()
				: a.bounds.CenterY() < b.bounds.CenterY();
		});

		std::vector<WbObject> beforeObjects;
		if (recordUndo && !inTransaction_)
		{
			beforeObjects = page->objects;
		}

		bool changed = false;
		if (axis == WbDistributeAxis::Horizontal)
		{
			const float totalSpan = items.back().bounds.Right() - items.front().bounds.Left();
			float totalSize = 0.0f;
			for (const auto& item : items) totalSize += item.bounds.width;

			if (totalSpan >= totalSize)
			{
				const float gap = (totalSpan - totalSize) / static_cast<float>(items.size() - 1);
				float cursor = items.front().bounds.Right() + gap;
				for (std::size_t k = 1; k + 1 < items.size(); ++k)
				{
					const float dx = cursor - items[k].bounds.Left();
					if (std::fabs(dx) > 1e-4f)
					{
						page->objects[items[k].idx].transform.tx += dx;
						changed = true;
					}
					cursor += items[k].bounds.width + gap;
				}
			}
			else
			{
				const float step = (items.back().bounds.CenterX() - items.front().bounds.CenterX()) /
					static_cast<float>(items.size() - 1);
				for (std::size_t k = 1; k + 1 < items.size(); ++k)
				{
					const float targetCenter = items.front().bounds.CenterX() + step * static_cast<float>(k);
					const float dx = targetCenter - items[k].bounds.CenterX();
					if (std::fabs(dx) > 1e-4f)
					{
						page->objects[items[k].idx].transform.tx += dx;
						changed = true;
					}
				}
			}
		}
		else
		{
			const float totalSpan = items.back().bounds.Bottom() - items.front().bounds.Top();
			float totalSize = 0.0f;
			for (const auto& item : items) totalSize += item.bounds.height;

			if (totalSpan >= totalSize)
			{
				const float gap = (totalSpan - totalSize) / static_cast<float>(items.size() - 1);
				float cursor = items.front().bounds.Bottom() + gap;
				for (std::size_t k = 1; k + 1 < items.size(); ++k)
				{
					const float dy = cursor - items[k].bounds.Top();
					if (std::fabs(dy) > 1e-4f)
					{
						page->objects[items[k].idx].transform.ty += dy;
						changed = true;
					}
					cursor += items[k].bounds.height + gap;
				}
			}
			else
			{
				const float step = (items.back().bounds.CenterY() - items.front().bounds.CenterY()) /
					static_cast<float>(items.size() - 1);
				for (std::size_t k = 1; k + 1 < items.size(); ++k)
				{
					const float targetCenter = items.front().bounds.CenterY() + step * static_cast<float>(k);
					const float dy = targetCenter - items[k].bounds.CenterY();
					if (std::fabs(dy) > 1e-4f)
					{
						page->objects[items[k].idx].transform.ty += dy;
						changed = true;
					}
				}
			}
		}

		if (!changed) return false;
		dirty_ = true;
		if (recordUndo && !inTransaction_)
		{
			PushPageObjectsDelta("Distribute Objects", page->id, std::move(beforeObjects), page->objects);
		}
		return true;
	}

	std::uint64_t WbDocumentStore::ComputeFnv1a64(const std::uint8_t* data, std::size_t size) noexcept
	{
		constexpr std::uint64_t kFnvOffset = 14695981039346656037ULL;
		constexpr std::uint64_t kFnvPrime = 1099511628211ULL;
		std::uint64_t hash = kFnvOffset;
		if (!data) return hash;
		for (std::size_t i = 0; i < size; ++i)
		{
			hash ^= static_cast<std::uint64_t>(data[i]);
			hash *= kFnvPrime;
		}
		return hash;
	}

	WbId WbDocumentStore::AddAsset(std::string mimeType, std::vector<std::uint8_t> bytes, std::string name)
	{
		const std::uint64_t hash = ComputeFnv1a64(bytes.data(), bytes.size());
		for (const auto& existing : doc_.assets)
		{
			if (existing.contentHash == hash && existing.mimeType == mimeType && existing.bytes == bytes)
			{
				return existing.id;
			}
		}

		WbAsset asset;
		asset.id = AllocateId();
		asset.mimeType = std::move(mimeType);
		asset.name = std::move(name);
		asset.contentHash = hash;
		asset.bytes = std::move(bytes);

		const WbId newId = asset.id;
		doc_.assets.push_back(std::move(asset));
		dirty_ = true;
		return newId;
	}

	const WbAsset* WbDocumentStore::GetAsset(WbId assetId) const noexcept
	{
		if (assetId == kWbInvalidId) return nullptr;
		for (const auto& asset : doc_.assets)
		{
			if (asset.id == assetId) return &asset;
		}
		return nullptr;
	}

	std::size_t WbDocumentStore::GarbageCollectUnusedAssets()
	{
		std::unordered_set<WbId> used;
		for (const auto& page : doc_.pages)
		{
			if (page.bgImageAssetId != kWbInvalidId)
			{
				used.insert(page.bgImageAssetId);
			}
			for (const auto& obj : page.objects)
			{
				if (obj.image.assetId != kWbInvalidId)
				{
					used.insert(obj.image.assetId);
				}
			}
		}

		const std::size_t before = doc_.assets.size();
		std::erase_if(doc_.assets, [&used](const WbAsset& asset) noexcept
		{
			return !used.contains(asset.id);
		});
		const std::size_t removed = before - doc_.assets.size();
		if (removed > 0)
		{
			dirty_ = true;
		}
		return removed;
	}

	void WbDocumentStore::SetMaxUndoSteps(std::size_t maxSteps) noexcept
	{
		maxUndoSteps_ = (std::max)(std::size_t{ 1 }, maxSteps);
		if (undoStack_.size() > maxUndoSteps_)
		{
			const std::size_t excess = undoStack_.size() - maxUndoSteps_;
			undoStack_.erase(undoStack_.begin(), undoStack_.begin() + static_cast<std::ptrdiff_t>(excess));
		}
	}

	void WbDocumentStore::BeginTransaction(std::string label)
	{
		if (inTransaction_) return;
		inTransaction_ = true;
		transactionLabel_ = std::move(label);
		transactionBeforeTitle_ = doc_.title;
		transactionBeforeActivePage_ = doc_.activePageIndex;
		transactionBeforePages_ = doc_.pages;
	}

	void WbDocumentStore::CommitTransaction()
	{
		if (!inTransaction_) return;
		inTransaction_ = false;
		const bool changed = (doc_.title != transactionBeforeTitle_) || (doc_.pages != transactionBeforePages_);
		if (changed)
		{
			PushPagesSnapshot(
				transactionLabel_.empty() ? "Batch Edit" : std::move(transactionLabel_),
				std::move(transactionBeforeTitle_),
				transactionBeforeActivePage_,
				std::move(transactionBeforePages_));
		}
		transactionLabel_.clear();
		transactionBeforeTitle_.clear();
		transactionBeforePages_.clear();
	}

	void WbDocumentStore::CancelTransaction()
	{
		if (!inTransaction_) return;
		inTransaction_ = false;
		doc_.title = std::move(transactionBeforeTitle_);
		doc_.pages = std::move(transactionBeforePages_);
		doc_.activePageIndex = doc_.pages.empty()
			? 0
			: (std::min)(transactionBeforeActivePage_, doc_.pages.size() - 1);
		transactionLabel_.clear();
		transactionBeforeTitle_.clear();
		transactionBeforePages_.clear();
	}

	std::string WbDocumentStore::UndoLabel() const
	{
		return undoStack_.empty() ? std::string{} : undoStack_.back().label;
	}

	std::string WbDocumentStore::RedoLabel() const
	{
		return redoStack_.empty() ? std::string{} : redoStack_.back().label;
	}

	void WbDocumentStore::PushUndoEntry(UndoEntry entry)
	{
		redoStack_.clear();
		undoStack_.push_back(std::move(entry));
		if (undoStack_.size() > maxUndoSteps_)
		{
			const std::size_t excess = undoStack_.size() - maxUndoSteps_;
			undoStack_.erase(undoStack_.begin(), undoStack_.begin() + static_cast<std::ptrdiff_t>(excess));
		}
	}

	void WbDocumentStore::PushPageObjectsDelta(
		std::string label,
		WbId pageId,
		std::vector<WbObject> beforeObjects,
		std::vector<WbObject> afterObjects)
	{
		if (beforeObjects == afterObjects) return;
		PageObjectsDelta delta;
		delta.pageId = pageId;
		delta.beforeObjects = std::move(beforeObjects);
		delta.afterObjects = std::move(afterObjects);
		PushUndoEntry(UndoEntry{ std::move(label), std::move(delta) });
	}

	void WbDocumentStore::PushPagesSnapshot(
		std::string label,
		std::string beforeTitle,
		std::size_t beforeActivePage,
		std::vector<WbPage> beforePages)
	{
		DocumentPagesSnapshot snap;
		snap.beforeTitle = std::move(beforeTitle);
		snap.afterTitle = doc_.title;
		snap.beforeActivePage = beforeActivePage;
		snap.afterActivePage = doc_.activePageIndex;
		snap.beforePages = std::move(beforePages);
		snap.afterPages = doc_.pages;
		PushUndoEntry(UndoEntry{ std::move(label), std::move(snap) });
	}

	void WbDocumentStore::ApplyEntry(const UndoEntry& entry, bool isUndo)
	{
		if (const auto* delta = std::get_if<PageObjectsDelta>(&entry.payload))
		{
			for (std::size_t i = 0; i < doc_.pages.size(); ++i)
			{
				if (doc_.pages[i].id == delta->pageId)
				{
					doc_.pages[i].objects = isUndo ? delta->beforeObjects : delta->afterObjects;
					doc_.activePageIndex = i;
					break;
				}
			}
		}
		else if (const auto* snap = std::get_if<DocumentPagesSnapshot>(&entry.payload))
		{
			doc_.title = isUndo ? snap->beforeTitle : snap->afterTitle;
			doc_.pages = isUndo ? snap->beforePages : snap->afterPages;
			const std::size_t targetActive = isUndo ? snap->beforeActivePage : snap->afterActivePage;
			doc_.activePageIndex = doc_.pages.empty()
				? 0
				: (std::min)(targetActive, doc_.pages.size() - 1);
		}
		dirty_ = true;
	}

	bool WbDocumentStore::Undo()
	{
		if (inTransaction_ || undoStack_.empty()) return false;
		UndoEntry entry = std::move(undoStack_.back());
		undoStack_.pop_back();
		ApplyEntry(entry, true);
		redoStack_.push_back(std::move(entry));
		return true;
	}

	bool WbDocumentStore::Redo()
	{
		if (inTransaction_ || redoStack_.empty()) return false;
		UndoEntry entry = std::move(redoStack_.back());
		redoStack_.pop_back();
		ApplyEntry(entry, false);
		undoStack_.push_back(std::move(entry));
		return true;
	}

	void WbDocumentStore::ClearHistory() noexcept
	{
		undoStack_.clear();
		redoStack_.clear();
	}
}
