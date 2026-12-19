#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

#include "WhiteboardPro.Types.h"

namespace Inkeys::WhiteboardPro
{
	class WbDocumentStore
	{
	public:
		static constexpr std::size_t kDefaultMaxUndoSteps = 200;

		WbDocumentStore();
		explicit WbDocumentStore(WbDocument doc);

		// Document lifecycle and metadata.
		[[nodiscard]] const WbDocument& Document() const noexcept { return doc_; }
		[[nodiscard]] WbDocument& MutableDocumentNoUndo() noexcept { return doc_; }
		void ReplaceDocument(WbDocument doc, bool resetHistory = true);

		[[nodiscard]] WbId AllocateId() noexcept;
		void SetTitle(std::string title, bool recordUndo = true);
		[[nodiscard]] const std::string& Title() const noexcept { return doc_.title; }

		[[nodiscard]] bool IsDirty() const noexcept { return dirty_; }
		void MarkDirty() noexcept { dirty_ = true; }
		void ClearDirty() noexcept { dirty_ = false; }

		// Page CRUD (>= 50 pages supported).
		[[nodiscard]] std::size_t PageCount() const noexcept { return doc_.pages.size(); }
		[[nodiscard]] std::size_t ActivePageIndex() const noexcept { return doc_.activePageIndex; }
		bool SetActivePageIndex(std::size_t index) noexcept;

		[[nodiscard]] WbPage* ActivePage() noexcept;
		[[nodiscard]] const WbPage* ActivePage() const noexcept;
		[[nodiscard]] WbPage* GetPage(std::size_t index) noexcept;
		[[nodiscard]] const WbPage* GetPage(std::size_t index) const noexcept;
		[[nodiscard]] WbPage* FindPageById(WbId pageId) noexcept;
		[[nodiscard]] const WbPage* FindPageById(WbId pageId) const noexcept;

		WbId AddPage(
			std::string name = {},
			WbColor bgColor = WbColor::White(),
			WbExtendedPattern pattern = WbExtendedPattern::Blank,
			bool makeActive = true);
		WbId InsertPage(
			std::size_t index,
			std::string name = {},
			WbColor bgColor = WbColor::White(),
			WbExtendedPattern pattern = WbExtendedPattern::Blank,
			bool makeActive = true);
		WbId DuplicatePage(std::size_t index, bool makeActive = true);
		bool DeletePage(std::size_t index);
		bool MovePage(std::size_t fromIndex, std::size_t toIndex);
		bool RenamePage(std::size_t index, std::string newName);
		bool SetPageStyle(
			std::size_t index,
			WbColor bgColor,
			WbExtendedPattern pattern,
			WbColor patternColor);
		bool SetPageBackgroundImage(std::size_t index, WbId assetId, float opacity = 1.0f);
		bool SetPageViewport(std::size_t index, double viewportX, double viewportY, float zoom) noexcept;

		// Object lookup.
		[[nodiscard]] WbObject* GetObject(WbId id, std::size_t pageIndex) noexcept;
		[[nodiscard]] const WbObject* GetObject(WbId id, std::size_t pageIndex) const noexcept;
		[[nodiscard]] WbObject* GetObjectOnActivePage(WbId id) noexcept;
		[[nodiscard]] const WbObject* GetObjectOnActivePage(WbId id) const noexcept;
		[[nodiscard]] WbObject* FindObject(WbId id, std::size_t* outPageIndex = nullptr) noexcept;
		[[nodiscard]] const WbObject* FindObject(WbId id, std::size_t* outPageIndex = nullptr) const noexcept;
		[[nodiscard]] std::vector<const WbObject*> GetPageObjectsSortedByZ(std::size_t pageIndex) const;
		[[nodiscard]] std::vector<WbId> GetGroupMemberIds(WbId groupId, std::size_t pageIndex) const;

		// Object CRUD (active page unless pageIndex specified).
		WbId AddObject(WbObject obj, bool recordUndo = true);
		WbId AddObjectToPage(std::size_t pageIndex, WbObject obj, bool recordUndo = true);
		bool RemoveObject(WbId id, bool recordUndo = true);
		bool RemoveObjects(const std::vector<WbId>& ids, bool recordUndo = true);
		bool RemoveObjectFromPage(std::size_t pageIndex, WbId id, bool recordUndo = true);
		bool ReplaceObject(const WbObject& obj, bool recordUndo = true);
		bool ReplaceObjects(const std::vector<WbObject>& objs, bool recordUndo = true);
		bool ClearActivePage(bool recordUndo = true);

		// Cloning and Infinite Clone.
		WbId CloneObject(
			WbId sourceId,
			WbVec2 offset = { 24.0f, 24.0f },
			bool clearInfiniteClone = true,
			bool recordUndo = true);
		std::vector<WbId> CloneObjects(
			const std::vector<WbId>& sourceIds,
			WbVec2 offset = { 24.0f, 24.0f },
			bool clearInfiniteClone = true,
			bool recordUndo = true);
		WbId SpawnInfiniteClone(
			WbId templateId,
			WbVec2 offset = { 0.0f, 0.0f },
			bool recordUndo = true);

		// Z-order, grouping, locking, visibility, infinite-clone flag.
		bool SetZOrder(const std::vector<WbId>& ids, WbZOrderOp op, bool recordUndo = true);
		WbId GroupObjects(const std::vector<WbId>& ids, bool recordUndo = true);
		bool UngroupObjects(const std::vector<WbId>& ids, bool recordUndo = true);
		bool SetLocked(const std::vector<WbId>& ids, bool locked, bool recordUndo = true);
		bool SetHidden(const std::vector<WbId>& ids, bool hidden, bool recordUndo = true);
		bool SetInfiniteClone(const std::vector<WbId>& ids, bool enabled, bool recordUndo = true);

		// Alignment & distribution on active page (skips locked objects).
		bool AlignObjects(const std::vector<WbId>& ids, WbAlignOp op, bool recordUndo = true);
		bool DistributeObjects(const std::vector<WbId>& ids, WbDistributeAxis axis, bool recordUndo = true);

		// Asset registry with FNV-1a deduplication.
		[[nodiscard]] static std::uint64_t ComputeFnv1a64(const std::uint8_t* data, std::size_t size) noexcept;
		WbId AddAsset(std::string mimeType, std::vector<std::uint8_t> bytes, std::string name = {});
		[[nodiscard]] const WbAsset* GetAsset(WbId assetId) const noexcept;
		std::size_t GarbageCollectUnusedAssets();

		// Undo/Redo command stack and transactions.
		void SetMaxUndoSteps(std::size_t maxSteps) noexcept;
		[[nodiscard]] std::size_t MaxUndoSteps() const noexcept { return maxUndoSteps_; }

		void BeginTransaction(std::string label = {});
		void CommitTransaction();
		void CancelTransaction();
		[[nodiscard]] bool InTransaction() const noexcept { return inTransaction_; }

		[[nodiscard]] bool CanUndo() const noexcept { return !undoStack_.empty(); }
		[[nodiscard]] bool CanRedo() const noexcept { return !redoStack_.empty(); }
		[[nodiscard]] std::size_t UndoCount() const noexcept { return undoStack_.size(); }
		[[nodiscard]] std::size_t RedoCount() const noexcept { return redoStack_.size(); }
		[[nodiscard]] std::string UndoLabel() const;
		[[nodiscard]] std::string RedoLabel() const;
		bool Undo();
		bool Redo();
		void ClearHistory() noexcept;

	private:
		struct PageObjectsDelta
		{
			WbId pageId = kWbInvalidId;
			std::vector<WbObject> beforeObjects;
			std::vector<WbObject> afterObjects;
		};

		struct DocumentPagesSnapshot
		{
			std::string beforeTitle;
			std::string afterTitle;
			std::size_t beforeActivePage = 0;
			std::size_t afterActivePage = 0;
			std::vector<WbPage> beforePages;
			std::vector<WbPage> afterPages;
		};

		struct UndoEntry
		{
			std::string label;
			std::variant<PageObjectsDelta, DocumentPagesSnapshot> payload;
		};

		void NormalizeAfterLoad() noexcept;
		[[nodiscard]] std::int32_t NextZOrder(const WbPage& page) const noexcept;
		void NormalizePageZOrders(WbPage& page) noexcept;
		[[nodiscard]] WbObject DeepCloneObject(const WbObject& src, WbVec2 offset, bool clearInfiniteClone) noexcept;
		[[nodiscard]] std::string MakeDefaultPageName(std::size_t oneBasedIndex) const;
		void PushUndoEntry(UndoEntry entry);
		void PushPageObjectsDelta(
			std::string label,
			WbId pageId,
			std::vector<WbObject> beforeObjects,
			std::vector<WbObject> afterObjects);
		void PushPagesSnapshot(
			std::string label,
			std::string beforeTitle,
			std::size_t beforeActivePage,
			std::vector<WbPage> beforePages);
		void ApplyEntry(const UndoEntry& entry, bool isUndo);

		WbDocument doc_;
		bool dirty_ = false;
		std::size_t maxUndoSteps_ = kDefaultMaxUndoSteps;
		std::vector<UndoEntry> undoStack_;
		std::vector<UndoEntry> redoStack_;

		bool inTransaction_ = false;
		std::string transactionLabel_;
		std::string transactionBeforeTitle_;
		std::size_t transactionBeforeActivePage_ = 0;
		std::vector<WbPage> transactionBeforePages_;
	};
}
