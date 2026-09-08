/*
 * tests_3rd_party.cpp
 *
 * Copyright 2009-2026
 * Giuseppe Penone <giuspen@gmail.com>
 * Evgenii Gurianov <https://github.com/txe>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston,
 * MA 02110-1301, USA.
 */

#include "ct_app.h"
#include "ct_misc_utils.h"
#include "ct_storage_control.h"
#include "ct_storage_multifile.h"
#include "ct_storage_xml.h"
#include "tests_common.h"
#include <iostream>

// Data copy-pasted from the ChatGPT Android App to the SourCherry App ends up
// containing invalid Unicode characters (UTF-16 surrogate halves written as
// numeric character references, e.g. &#55357;&#56399;). Such a node.xml file
// cannot be parsed at all. CherryTree must not crash on it: the node content
// is skipped, replaced with a "PARSING ERROR" text and the node is set
// read-only. This must also hold after saving and reopening the document.
class TestCtAppSC : public CtApp
{
public:
    TestCtAppSC()
     : CtApp{"_test_sourcherry", Gio::APPLICATION_NON_UNIQUE}
    {
        _no_gui = true;
    }

private:
    void on_open(const Gio::Application::type_vec_files& files, const Glib::ustring& hint) final;
    void _run_test(const fs::path doc_filepath_from);
    void _check_bad_node_recovered(CtMainWin* pWin);
};

void TestCtAppSC::on_open(const Gio::Application::type_vec_files& files, const Glib::ustring& /*hint*/)
{
    _on_startup();
    ASSERT_EQ(1, files.size());
    _run_test(files.front()->get_path());
}

void TestCtAppSC::_check_bad_node_recovered(CtMainWin* pWin)
{
    // the node with the unparsable content is present, read-only and
    // its content has been replaced with the parsing error marker
    CtTreeIter ctTreeIter = pWin->get_tree_store().get_node_from_node_name("ChatGPT");
    ASSERT_TRUE(ctTreeIter);
    Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = ctTreeIter.get_node_text_buffer();
    ASSERT_TRUE(pTextBuffer);
    ASSERT_EQ("PARSING ERROR", pTextBuffer->get_text());
    ASSERT_TRUE(ctTreeIter.get_node_read_only());
}

void TestCtAppSC::_run_test(const fs::path doc_filepath_from)
{
    CtMainWin* pWin = _create_window(true/*start_hidden*/);
    // tree empty
    ASSERT_FALSE(pWin->get_tree_store().get_iter_first());

    // load the document with the unparsable node
    ASSERT_TRUE(pWin->file_open(doc_filepath_from, ""/*node_to_focus*/, ""/*anchor_to_focus*/));
    _check_bad_node_recovered(pWin);

    // save the document to a temporary copy
    fs::path tmp_dirpath = pWin->get_ct_tmp()->getHiddenDirPath("UT");
    fs::path tmp_saved_dirpath = tmp_dirpath / "SourCherry_saved";
    if (fs::is_directory(tmp_saved_dirpath)) fs::remove_all(tmp_saved_dirpath);
    pWin->file_save_as(tmp_saved_dirpath.string(), CtDocType::MultiFile, ""/*password*/);

    // close this window/tree
    pWin->force_exit() = true;
    remove_window(*pWin);

    // reopen the saved copy: the node must still be present, read-only
    // and its content must still be the parsing error marker
    CtMainWin* pWin2 = _create_window(true/*start_hidden*/);
    ASSERT_FALSE(pWin2->get_tree_store().get_iter_first());
    ASSERT_TRUE(pWin2->file_open(tmp_saved_dirpath, ""/*node_to_focus*/, ""/*anchor_to_focus*/));
    _check_bad_node_recovered(pWin2);
    pWin2->force_exit() = true;
    remove_window(*pWin2);

    fs::remove_all(tmp_saved_dirpath);
}

class SourCherryBadUnicodeTests : public ::testing::TestWithParam<std::string>
{
};

TEST_P(SourCherryBadUnicodeTests, ChecksOpenSaveReopen)
{
    const std::string in_doc_path = GetParam();
    const std::vector<std::string> vec_args{"cherrytree", in_doc_path};
    gchar** pp_args = CtStrUtil::vector_to_array(vec_args);
    TestCtAppSC testCtApp{};
    testCtApp.run(vec_args.size(), pp_args);
    g_strfreev(pp_args);
}

INSTANTIATE_TEST_CASE_P(
        SourCherry,
        SourCherryBadUnicodeTests,
        ::testing::Values(UT::testMultiFileSourCherry));

// A node.xml whose invalid Unicode character references are in the node
// attributes (not in the content) cannot be recovered by removing the XML
// body. The node must be opened as a read-only placeholder - never crash.
class TestCtAppSCBadAttr : public CtApp
{
public:
    TestCtAppSCBadAttr()
     : CtApp{"_test_sourcherry_bad_attr", Gio::APPLICATION_NON_UNIQUE}
    {
        _no_gui = true;
    }

private:
    void on_open(const Gio::Application::type_vec_files& files, const Glib::ustring& /*hint*/) final
    {
        _on_startup();
        ASSERT_EQ(1, files.size());
        CtMainWin* pWin = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin->file_open(files.front()->get_path(), ""/*node_to_focus*/, ""/*anchor_to_focus*/));

        // the node with the unparsable attributes is present as a placeholder
        CtTreeIter ctTreeIter = pWin->get_tree_store().get_node_from_node_name("PARSING ERROR");
        ASSERT_TRUE(ctTreeIter);
        Glib::RefPtr<Gtk::TextBuffer> pTextBuffer = ctTreeIter.get_node_text_buffer();
        ASSERT_TRUE(pTextBuffer);
        ASSERT_EQ("PARSING ERROR", pTextBuffer->get_text());
        ASSERT_TRUE(ctTreeIter.get_node_read_only());

        // the other nodes are still loaded
        ASSERT_TRUE(pWin->get_tree_store().get_node_from_node_name("ChatGPT"));

        pWin->force_exit() = true;
        remove_window(*pWin);
    }
};

TEST(SourCherryBadUnicodeTests, ChecksNodeWithBadAttributesOpensAsPlaceholder)
{
    // build at runtime a document with an extra node whose invalid character
    // references are in the node attributes (not removable with the body)
    const fs::path tmp_doc_dirpath = fs::path{Glib::get_tmp_dir()} / "SourCherry_bad_attr_ut";
    if (fs::is_directory(tmp_doc_dirpath)) fs::remove_all(tmp_doc_dirpath);
    g_mkdir_with_parents((tmp_doc_dirpath / "222").c_str(), 0755);
    g_mkdir_with_parents((tmp_doc_dirpath / "113").c_str(), 0755);
    // copy the node with the bad content from the test data
    const fs::path test_node_xml_path = fs::path{UT::testMultiFileSourCherry} / "113" / CtStorageMultiFile::NODE_XML;
    Glib::file_set_contents((tmp_doc_dirpath / "113" / CtStorageMultiFile::NODE_XML).string(),
                            Glib::file_get_contents(test_node_xml_path.string()));
    const std::string bad_node_xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<cherrytree>\n"
        "<node name=\"ChatGPT &#55357;&#56399;\" unique_id=\"222\" master_id=\"0\" prog_lang=\"custom-colors\" tags=\"\" readonly=\"0\" nosearch_me=\"0\" nosearch_ch=\"0\" custom_icon_id=\"0\" is_bold=\"0\" foreground=\"\" ts_creation=\"1761266669\" ts_lastsave=\"1761266669\">\n"
        "<rich_text>ok</rich_text></node></cherrytree>";
    Glib::file_set_contents((tmp_doc_dirpath / "222" / CtStorageMultiFile::NODE_XML).string(), bad_node_xml);
    Glib::file_set_contents((tmp_doc_dirpath / CtStorageMultiFile::SUBNODES_LST).string(), "113,222");

    const std::vector<std::string> vec_args{"cherrytree", tmp_doc_dirpath.string()};
    gchar** pp_args = CtStrUtil::vector_to_array(vec_args);
    TestCtAppSCBadAttr testCtApp{};
    testCtApp.run(vec_args.size(), pp_args);
    g_strfreev(pp_args);

    fs::remove_all(tmp_doc_dirpath);
}

// A node directory can end up present on disk but not referenced by any subnodes.lst (an
// "orphan"), e.g. after a move/save desync. Such a dir is never walked at load, so its id
// is invisible to node_id_get(), which would then hand the same id to a brand new node -
// corrupting subnodes.lst (a dangling reference that crashes at the next startup).
// CherryTree must (1) never reuse an id that exists on disk and (2) recover the orphaned
// content into a synthesized "Recovered Nodes" node so nothing is lost.
class TestCtAppOrphanRecovery : public CtApp
{
public:
    TestCtAppOrphanRecovery()
     : CtApp{"_test_orphan_recovery", Gio::APPLICATION_NON_UNIQUE}
    {
        _no_gui = true;
    }

private:
    void on_open(const Gio::Application::type_vec_files& files, const Glib::ustring& /*hint*/) final
    {
        _on_startup();
        ASSERT_EQ(1, files.size());
        CtMainWin* pWin = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin->file_open(files.front()->get_path(), ""/*node_to_focus*/, ""/*anchor_to_focus*/));

        CtTreeStore& treeStore = pWin->get_tree_store();
        // the reachable node is loaded
        ASSERT_TRUE(treeStore.get_node_from_node_name("KeepNote"));
        // the orphaned node has been recovered into the tree ...
        ASSERT_TRUE(treeStore.get_node_from_node_name("OrphanNote"));
        // ... under a synthesized "Recovered Nodes" parent
        ASSERT_TRUE(treeStore.get_node_from_node_name("Recovered Nodes"));
        // a freshly allocated node id must not collide with the orphan's on-disk id (11):
        // pre-fix this returned exactly 11 (max loaded id 10, +1)
        ASSERT_GT(treeStore.node_id_get(), (gint64)11);

        // save to a fresh copy and reopen: both nodes must still load, proving the
        // rewritten hierarchy has no dangling subnodes.lst reference (no startup crash)
        fs::path tmp_dirpath = pWin->get_ct_tmp()->getHiddenDirPath("UTorphan");
        fs::path tmp_saved_dirpath = tmp_dirpath / "orphan_saved";
        if (fs::is_directory(tmp_saved_dirpath)) fs::remove_all(tmp_saved_dirpath);
        pWin->file_save_as(tmp_saved_dirpath.string(), CtDocType::MultiFile, ""/*password*/);
        pWin->force_exit() = true;
        remove_window(*pWin);

        CtMainWin* pWin2 = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin2->file_open(tmp_saved_dirpath, ""/*node_to_focus*/, ""/*anchor_to_focus*/));
        ASSERT_TRUE(pWin2->get_tree_store().get_node_from_node_name("KeepNote"));
        ASSERT_TRUE(pWin2->get_tree_store().get_node_from_node_name("OrphanNote"));
        pWin2->force_exit() = true;
        remove_window(*pWin2);

        fs::remove_all(tmp_saved_dirpath);
    }
};

TEST(MultiFileOrphanRecoveryTests, RecoversOrphanAndAvoidsIdCollision)
{
    auto f_node_xml = [](const char* name, const gint64 uid)->std::string{
        return std::string{"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<cherrytree>\n<node name=\""} + name +
            "\" unique_id=\"" + std::to_string(uid) +
            "\" master_id=\"0\" prog_lang=\"custom-colors\" tags=\"\" readonly=\"0\" nosearch_me=\"0\""
            " nosearch_ch=\"0\" custom_icon_id=\"0\" is_bold=\"0\" foreground=\"\" ts_creation=\"1761266669\""
            " ts_lastsave=\"1761266669\">\n<rich_text>" + name + "</rich_text></node></cherrytree>";
    };

    const fs::path tmp_doc_dirpath = fs::path{Glib::get_tmp_dir()} / "MultiFile_orphan_ut";
    if (fs::is_directory(tmp_doc_dirpath)) fs::remove_all(tmp_doc_dirpath);
    // node 10 is reachable; its child dir 10/11 is an orphan because 10/subnodes.lst is
    // intentionally absent (nothing references node 11)
    g_mkdir_with_parents((tmp_doc_dirpath / "10" / "11").c_str(), 0755);
    Glib::file_set_contents((tmp_doc_dirpath / "10" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("KeepNote", 10));
    Glib::file_set_contents((tmp_doc_dirpath / "10" / "11" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("OrphanNote", 11));
    Glib::file_set_contents((tmp_doc_dirpath / CtStorageMultiFile::SUBNODES_LST).string(), "10");

    const std::vector<std::string> vec_args{"cherrytree", tmp_doc_dirpath.string()};
    gchar** pp_args = CtStrUtil::vector_to_array(vec_args);
    TestCtAppOrphanRecovery testCtApp{};
    testCtApp.run(vec_args.size(), pp_args);
    g_strfreev(pp_args);

    fs::remove_all(tmp_doc_dirpath);
}

// Harder case: an orphaned subtree whose node ids collide with ids already used by the
// loaded tree (this is what a real corrupted store looks like - the orphan's id was
// reissued to a live node). Recovery must give each colliding node a fresh id on disk
// (rewriting node.xml unique_id + renaming its dir + fixing the parent subnodes.lst),
// including nodes nested inside the orphaned subtree, so the reopened tree is consistent.
class TestCtAppOrphanCollision : public CtApp
{
public:
    TestCtAppOrphanCollision()
     : CtApp{"_test_orphan_collision", Gio::APPLICATION_NON_UNIQUE}
    {
        _no_gui = true;
    }

private:
    static void _assert_all_present_and_unique(CtMainWin* pWin)
    {
        CtTreeStore& treeStore = pWin->get_tree_store();
        CtTreeIter itKeepA  = treeStore.get_node_from_node_name("KeepA");
        CtTreeIter itKeepB  = treeStore.get_node_from_node_name("KeepB");
        CtTreeIter itOrphan = treeStore.get_node_from_node_name("OrphanCollide");
        CtTreeIter itNested = treeStore.get_node_from_node_name("NestedCollide");
        ASSERT_TRUE(itKeepA);
        ASSERT_TRUE(itKeepB);
        ASSERT_TRUE(itOrphan);   // colliding orphan recovered ...
        ASSERT_TRUE(itNested);   // ... together with its colliding nested child
        // every node id in the loaded tree must be unique (no residual collision)
        std::set<gint64> ids{itKeepA.get_node_id(), itKeepB.get_node_id(),
                             itOrphan.get_node_id(), itNested.get_node_id()};
        ASSERT_EQ((size_t)4, ids.size());
    }

    void on_open(const Gio::Application::type_vec_files& files, const Glib::ustring& /*hint*/) final
    {
        _on_startup();
        ASSERT_EQ(1, files.size());
        CtMainWin* pWin = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin->file_open(files.front()->get_path(), ""/*node_to_focus*/, ""/*anchor_to_focus*/));
        _assert_all_present_and_unique(pWin);

        // save to a fresh copy and reopen: the reassigned-on-disk hierarchy must round-trip
        fs::path tmp_dirpath = pWin->get_ct_tmp()->getHiddenDirPath("UTcollide");
        fs::path tmp_saved_dirpath = tmp_dirpath / "collide_saved";
        if (fs::is_directory(tmp_saved_dirpath)) fs::remove_all(tmp_saved_dirpath);
        pWin->file_save_as(tmp_saved_dirpath.string(), CtDocType::MultiFile, ""/*password*/);
        pWin->force_exit() = true;
        remove_window(*pWin);

        CtMainWin* pWin2 = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin2->file_open(tmp_saved_dirpath, ""/*node_to_focus*/, ""/*anchor_to_focus*/));
        _assert_all_present_and_unique(pWin2);
        pWin2->force_exit() = true;
        remove_window(*pWin2);

        fs::remove_all(tmp_saved_dirpath);
    }
};

TEST(MultiFileOrphanRecoveryTests, RecoversCollidingOrphanSubtree)
{
    auto f_node_xml = [](const char* name, const gint64 uid)->std::string{
        return std::string{"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<cherrytree>\n<node name=\""} + name +
            "\" unique_id=\"" + std::to_string(uid) +
            "\" master_id=\"0\" prog_lang=\"custom-colors\" tags=\"\" readonly=\"0\" nosearch_me=\"0\""
            " nosearch_ch=\"0\" custom_icon_id=\"0\" is_bold=\"0\" foreground=\"\" ts_creation=\"1761266669\""
            " ts_lastsave=\"1761266669\">\n<rich_text>" + name + "</rich_text></node></cherrytree>";
    };

    const fs::path tmp_doc_dirpath = fs::path{Glib::get_tmp_dir()} / "MultiFile_collide_ut";
    if (fs::is_directory(tmp_doc_dirpath)) fs::remove_all(tmp_doc_dirpath);
    // reachable nodes 5 (KeepA) and 7 (KeepB); orphaned subtree under 5 that is NOT listed
    // in 5/subnodes.lst (absent): dir 5/7 (id 7 collides with KeepB) holding a child 5/7/5
    // (id 5 collides with KeepA)
    g_mkdir_with_parents((tmp_doc_dirpath / "5" / "7" / "5").c_str(), 0755);
    g_mkdir_with_parents((tmp_doc_dirpath / "7").c_str(), 0755);
    Glib::file_set_contents((tmp_doc_dirpath / "5" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("KeepA", 5));
    Glib::file_set_contents((tmp_doc_dirpath / "7" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("KeepB", 7));
    Glib::file_set_contents((tmp_doc_dirpath / "5" / "7" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("OrphanCollide", 7));
    Glib::file_set_contents((tmp_doc_dirpath / "5" / "7" / "5" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("NestedCollide", 5));
    Glib::file_set_contents((tmp_doc_dirpath / "5" / "7" / CtStorageMultiFile::SUBNODES_LST).string(), "5");
    Glib::file_set_contents((tmp_doc_dirpath / CtStorageMultiFile::SUBNODES_LST).string(), "5,7");

    const std::vector<std::string> vec_args{"cherrytree", tmp_doc_dirpath.string()};
    gchar** pp_args = CtStrUtil::vector_to_array(vec_args);
    TestCtAppOrphanCollision testCtApp{};
    testCtApp.run(vec_args.size(), pp_args);
    g_strfreev(pp_args);

    fs::remove_all(tmp_doc_dirpath);
}

// walk every subnodes.lst from the root: each listed id must be a directory on disk.
// A subnodes.lst entry pointing to a non-existing dir is the corruption that made
// CherryTree crash at the next startup (reported against a real document).
static bool check_no_dangling_subnodes(const fs::path& doc_dirpath)
{
    bool ok{true};
    std::function<void(const fs::path&)> f_walk = [&](const fs::path& d){
        const fs::path lst = d / CtStorageMultiFile::SUBNODES_LST;
        if (not fs::is_regular_file(lst)) return;
        const std::string csv = Glib::file_get_contents(lst.string());
        for (const gint64 id : CtStrUtil::gstring_split_to_int64(csv.c_str(), ",")) {
            const fs::path child = d / std::to_string(id);
            if (not fs::is_directory(child)) {
                std::cerr << "DANGLING subnodes.lst entry: " << lst.string() << " -> " << id << std::endl;
                ok = false;
                continue;
            }
            f_walk(child);
        }
    };
    f_walk(doc_dirpath);
    return ok;
}

// every node dir's name must agree with its node.xml unique_id, otherwise the tree will
// not find the dir at the path it computes and the node keeps being reshuffled at every
// save/load cycle
static bool check_dir_ids_consistent(const fs::path& doc_dirpath)
{
    bool ok{true};
    std::function<void(const fs::path&)> f_walk = [&](const fs::path& d){
        for (const fs::path& p : fs::get_dir_entries(d)) {
            if (not fs::is_directory(p)) continue;
            const std::string name = p.filename().string();
            if (name == CtStorageMultiFile::BEFORE_SAVE) continue;
            if (name.empty() or name[0] < '0' or name[0] > '9') { f_walk(p); continue; }
            const fs::path node_xml_path = p / CtStorageMultiFile::NODE_XML;
            if (not fs::is_regular_file(node_xml_path)) { f_walk(p); continue; }
            try {
                std::unique_ptr<xmlpp::DomParser> parser = CtStorageXml::get_parser(node_xml_path);
                auto xml_element = dynamic_cast<xmlpp::Element*>(parser->get_document()->get_root_node()->get_first_child("node"));
                if (xml_element and xml_element->get_attribute_value("unique_id") != name) {
                    std::cerr << "INCONSISTENT id: dir " << p.string() << " has unique_id="
                              << xml_element->get_attribute_value("unique_id") << std::endl;
                    ok = false;
                }
            }
            catch (std::exception& ex) {
                // unparsable node.xml (e.g. the SourCherry bad Unicode node): the loader
                // handles it with a placeholder whose unique_id is the dir name, so it is
                // inherently consistent - skip it rather than failing the check
                std::cerr << "NOTE unparsable (skipped): " << node_xml_path.string() << " : " << ex.what() << std::endl;
            }
            f_walk(p);
        }
    };
    f_walk(doc_dirpath);
    return ok;
}

// Reproduces the corruption reported against a real document: the store contains node
// dirs whose node.xml unique_ids are duplicated (three nodes claiming id 552) or do not
// match the dir name (dir 564 holding id 546, itself duplicated with the real node 546).
// At load the duplicates get fresh ids whose dirs do not exist on disk. Creating a new
// node used to trigger a full hierarchy rewrite that wrote those fresh ids into the
// parent's subnodes.lst - dangling references that crashed CherryTree at the next
// startup. After the fix the save must leave every subnodes.lst consistent, and the
// orphaned dirs must be recovered (normalized) at the next open.
class TestCtAppNewNodeNoDangling : public CtApp
{
public:
    TestCtAppNewNodeNoDangling()
     : CtApp{"_test_new_node_no_dangling", Gio::APPLICATION_NON_UNIQUE}
    {
        _no_gui = true;
    }

private:
    void on_open(const Gio::Application::type_vec_files& files, const Glib::ustring& /*hint*/) final
    {
        _on_startup();
        ASSERT_EQ(1, files.size());
        const fs::path doc_dirpath = files.front()->get_path();

        CtMainWin* pWin = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin->file_open(doc_dirpath, "", ""));

        CtTreeStore& treeStore = pWin->get_tree_store();
        // all nodes loaded (the duplicated ones keep their names after id reallocation)
        ASSERT_TRUE(treeStore.get_node_from_node_name("Note552"));
        ASSERT_TRUE(treeStore.get_node_from_node_name("Note552-dup1"));
        ASSERT_TRUE(treeStore.get_node_from_node_name("Note552-dup2"));
        ASSERT_TRUE(treeStore.get_node_from_node_name("Note546"));
        ASSERT_TRUE(treeStore.get_node_from_node_name("Note546-dup"));

        // create a new node under "s521" (the reported repro)
        CtTreeIter parentIter = treeStore.get_node_from_node_name("s521");
        ASSERT_TRUE(parentIter);
        CtNodeData nodeData{};
        nodeData.name = "NewUnder521";
        nodeData.syntax = CtConst::RICH_TEXT_ID;
        nodeData.nodeId = treeStore.node_id_get();
        nodeData.pTextBuffer = pWin->get_new_text_buffer();
        nodeData.tsCreation = nodeData.tsLastSave = std::time(nullptr);
        Gtk::TreeModel::iterator new_iter = treeStore.append_node(&nodeData, &parentIter);
        treeStore.to_ct_tree_iter(new_iter).pending_new_db_node();
        pWin->update_window_save_needed(CtSaveNeededUpdType::nbuf);

        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));

        // the saved store must not contain any dangling subnodes.lst reference
        ASSERT_TRUE(check_no_dangling_subnodes(doc_dirpath));
        // the parent list must contain the new node and the dirs that exist, and nothing else
        const fs::path s521_lst = doc_dirpath / "56" / "271" / "521" / CtStorageMultiFile::SUBNODES_LST;
        ASSERT_EQ("545,552," + std::to_string(nodeData.nodeId), Glib::file_get_contents(s521_lst.string()));

        pWin->force_exit() = true;
        remove_window(*pWin);

        // reopen: no crash, everything present, orphans recovered under "Recovered Nodes"
        CtMainWin* pWin2 = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin2->file_open(doc_dirpath, "", ""));
        CtTreeStore& treeStore2 = pWin2->get_tree_store();
        ASSERT_TRUE(treeStore2.get_node_from_node_name("s521"));
        ASSERT_TRUE(treeStore2.get_node_from_node_name("NewUnder521"));
        ASSERT_TRUE(treeStore2.get_node_from_node_name("Note552"));
        ASSERT_TRUE(treeStore2.get_node_from_node_name("Note546"));
        ASSERT_TRUE(treeStore2.get_node_from_node_name("Recovered Nodes"));
        ASSERT_TRUE(treeStore2.get_node_from_node_name("Note552-dup1"));
        ASSERT_TRUE(treeStore2.get_node_from_node_name("Note552-dup2"));
        ASSERT_TRUE(treeStore2.get_node_from_node_name("Note546-dup"));
        // after recovery the store is fully consistent: no dangling references and
        // every node dir's name agrees with its node.xml unique_id
        ASSERT_TRUE(check_no_dangling_subnodes(doc_dirpath));
        ASSERT_TRUE(check_dir_ids_consistent(doc_dirpath));
        pWin2->force_exit() = true;
        remove_window(*pWin2);
    }
};

TEST(MultiFileNewNodeTests, NewNodeDoesNotCorruptSubnodesLst)
{
    auto f_node_xml = [](const char* name, const gint64 uid)->std::string{
        return std::string{"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<cherrytree>\n<node name=\""} + name +
            "\" unique_id=\"" + std::to_string(uid) +
            "\" master_id=\"0\" prog_lang=\"custom-colors\" tags=\"\" readonly=\"0\" nosearch_me=\"0\""
            " nosearch_ch=\"0\" custom_icon_id=\"0\" is_bold=\"0\" foreground=\"\" ts_creation=\"1761266669\""
            " ts_lastsave=\"1761266669\">\n<rich_text>" + name + "</rich_text></node></cherrytree>";
    };

    const fs::path tmp_doc_dirpath = fs::path{Glib::get_tmp_dir()} / "MultiFile_new_node_ut";
    if (fs::is_directory(tmp_doc_dirpath)) fs::remove_all(tmp_doc_dirpath);
    // structure mirroring the reported real document corruption:
    // - node 521 (under 56/271) with children 545, 552, 559, 563, 564
    // - dirs 559/563 duplicate node 552's unique_id; dir 564 holds unique_id 546
    //   (mismatched dir name) while the real node 546 lives under 113/115
    // - a dangling entry 999 in 521's subnodes.lst (as found in the real document)
    for (const char* dir : {"56/271/521/545", "56/271/521/552", "56/271/521/559", "56/271/521/563",
                            "56/271/521/564", "113/115/546"}) {
        g_mkdir_with_parents((tmp_doc_dirpath / dir).c_str(), 0755);
    }
    Glib::file_set_contents((tmp_doc_dirpath / "56" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("s56", 56));
    Glib::file_set_contents((tmp_doc_dirpath / "56" / "271" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("s271", 271));
    Glib::file_set_contents((tmp_doc_dirpath / "56" / "271" / "521" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("s521", 521));
    Glib::file_set_contents((tmp_doc_dirpath / "56" / "271" / "521" / "545" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("Note545", 545));
    Glib::file_set_contents((tmp_doc_dirpath / "56" / "271" / "521" / "552" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("Note552", 552));
    Glib::file_set_contents((tmp_doc_dirpath / "56" / "271" / "521" / "559" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("Note552-dup1", 552));
    Glib::file_set_contents((tmp_doc_dirpath / "56" / "271" / "521" / "563" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("Note552-dup2", 552));
    Glib::file_set_contents((tmp_doc_dirpath / "56" / "271" / "521" / "564" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("Note546-dup", 546));
    Glib::file_set_contents((tmp_doc_dirpath / "113" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("s113", 113));
    Glib::file_set_contents((tmp_doc_dirpath / "113" / "115" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("s115", 115));
    Glib::file_set_contents((tmp_doc_dirpath / "113" / "115" / "546" / CtStorageMultiFile::NODE_XML).string(), f_node_xml("Note546", 546));
    Glib::file_set_contents((tmp_doc_dirpath / CtStorageMultiFile::SUBNODES_LST).string(), "56,113");
    Glib::file_set_contents((tmp_doc_dirpath / "56" / CtStorageMultiFile::SUBNODES_LST).string(), "271");
    Glib::file_set_contents((tmp_doc_dirpath / "56" / "271" / CtStorageMultiFile::SUBNODES_LST).string(), "521");
    Glib::file_set_contents((tmp_doc_dirpath / "56" / "271" / "521" / CtStorageMultiFile::SUBNODES_LST).string(), "545,552,559,563,564,999");
    Glib::file_set_contents((tmp_doc_dirpath / "113" / CtStorageMultiFile::SUBNODES_LST).string(), "115");
    Glib::file_set_contents((tmp_doc_dirpath / "113" / "115" / CtStorageMultiFile::SUBNODES_LST).string(), "546");

    const std::vector<std::string> vec_args{"cherrytree", tmp_doc_dirpath.string()};
    gchar** pp_args = CtStrUtil::vector_to_array(vec_args);
    TestCtAppNewNodeNoDangling testCtApp{};
    testCtApp.run(vec_args.size(), pp_args);
    g_strfreev(pp_args);

    fs::remove_all(tmp_doc_dirpath);
}

// End-to-end check against a real (possibly large) multifile document: the document
// directory is given through the CT_E2E_DOC environment variable (the test is skipped
// when unset). The doc is copied (the original is never touched), opened, a new top
// level node is created, the doc is saved: no subnodes.lst may reference a non-existing
// dir. Then the doc is reopened: every node must load (orphans recovered under
// "Recovered Nodes") and every node dir's name must agree with its node.xml unique_id.
class TestCtAppE2ERealDoc : public CtApp
{
public:
    TestCtAppE2ERealDoc()
     : CtApp{"_test_e2e_real_doc", Gio::APPLICATION_NON_UNIQUE}
    {
        _no_gui = true;
    }

private:
    void on_open(const Gio::Application::type_vec_files& files, const Glib::ustring& /*hint*/) final
    {
        _on_startup();
        ASSERT_EQ(1, files.size());
        const fs::path doc_dirpath = files.front()->get_path();

        CtMainWin* pWin = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin->file_open(doc_dirpath, "", ""));

        // create a new top level node
        CtTreeStore& treeStore = pWin->get_tree_store();
        CtNodeData nodeData{};
        nodeData.name = "E2E New Node";
        nodeData.syntax = CtConst::RICH_TEXT_ID;
        nodeData.nodeId = treeStore.node_id_get();
        nodeData.pTextBuffer = pWin->get_new_text_buffer();
        nodeData.tsCreation = nodeData.tsLastSave = std::time(nullptr);
        Gtk::TreeModel::iterator new_iter = treeStore.append_node(&nodeData);
        treeStore.to_ct_tree_iter(new_iter).pending_new_db_node();
        pWin->update_window_save_needed(CtSaveNeededUpdType::nbuf);

        ASSERT_TRUE(pWin->file_save(false/*need_vacuum*/));
        ASSERT_TRUE(check_no_dangling_subnodes(doc_dirpath));

        pWin->force_exit() = true;
        remove_window(*pWin);

        CtMainWin* pWin2 = _create_window(true/*start_hidden*/);
        ASSERT_TRUE(pWin2->file_open(doc_dirpath, "", ""));
        ASSERT_TRUE(pWin2->get_tree_store().get_node_from_node_name("E2E New Node"));
        ASSERT_TRUE(check_no_dangling_subnodes(doc_dirpath));
        ASSERT_TRUE(check_dir_ids_consistent(doc_dirpath));
        pWin2->force_exit() = true;
        remove_window(*pWin2);
    }
};

TEST(MultiFileE2ETests, RealDocOpenNewNodeSaveReopen)
{
    const char* envDoc = g_getenv("CT_E2E_DOC");
    if (nullptr == envDoc or not fs::is_directory(envDoc)) {
        GTEST_SKIP() << "CT_E2E_DOC not set to a multifile document directory";
        return;
    }

    // work on a copy: never touch the original document
    const fs::path tmp_doc_dirpath = fs::path{Glib::get_tmp_dir()} / "E2E_doc_copy";
    if (fs::is_directory(tmp_doc_dirpath)) fs::remove_all(tmp_doc_dirpath);
    std::function<void(const fs::path&, const fs::path&)> f_copy_dir = [&](const fs::path& from, const fs::path& to){
        g_mkdir(to.c_str(), 0755);
        for (const fs::path& entry : fs::get_dir_entries(from)) {
            if (fs::is_directory(entry)) f_copy_dir(entry, to / entry.filename());
            else fs::copy_file(entry, to / entry.filename());
        }
    };
    f_copy_dir(fs::path{envDoc}, tmp_doc_dirpath);

    const std::vector<std::string> vec_args{"cherrytree", tmp_doc_dirpath.string()};
    gchar** pp_args = CtStrUtil::vector_to_array(vec_args);
    TestCtAppE2ERealDoc testCtApp{};
    testCtApp.run(vec_args.size(), pp_args);
    g_strfreev(pp_args);

    fs::remove_all(tmp_doc_dirpath);
}
