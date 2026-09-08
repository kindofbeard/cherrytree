/*
 * ct_storage_multifile.cc
 *
 * Copyright 2009-2025
 * Giuseppe Penone <giuspen@gmail.com>
 * Evgenii Gurianov <https://github.com/txe>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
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

#include "ct_storage_multifile.h"
#include "ct_storage_xml.h"
#include "ct_storage_control.h"
#include "ct_main_win.h"
#include "ct_logging.h"
#include <glib/gstdio.h>

/*static*/const std::string CtStorageMultiFile::SUBNODES_LST{"subnodes.lst"};
/*static*/const std::string CtStorageMultiFile::BOOKMARKS_LST{"bookmarks.lst"};
/*static*/const std::string CtStorageMultiFile::NODE_XML{"node.xml"};
/*static*/const std::string CtStorageMultiFile::BEFORE_SAVE{".before"};

CtStorageMultiFile::CtStorageMultiFile(CtMainWin* pCtMainWin)
 : _pCtMainWin{pCtMainWin}
 , _pCtConfig{pCtMainWin->get_ct_config()}
{}

bool CtStorageMultiFile::save_treestore(const fs::path& dir_path,
                                        const CtStorageSyncPending& syncPending,
                                        Glib::ustring& error,
                                        const CtExporting export_type,
                                        const std::map<gint64, gint64>* pExpoMasterReassign/*= nullptr*/,
                                        const int start_offset/*= 0*/,
                                        const int end_offset/*= -1*/)
{
    try {
        CtTreeStore& ct_tree_store = _pCtMainWin->get_tree_store();
        if (_dir_path.empty()) {
            // it's the first time (or an export), a new folder will be created
            if (g_mkdir(dir_path.c_str(), 0755) < 0) {
                error = Glib::ustring{"failed to create "} + dir_path.string();
                return false;
            }
            _dir_path = dir_path;

            if ( CtExporting::NONESAVEAS == export_type or
                 CtExporting::ALL_TREE == export_type )
            {
                // save bookmarks
                _write_bookmarks_to_disk(ct_tree_store.bookmarks_get());
            }
            CtStorageNodeState node_state;
            node_state.is_update_of_existing = false; // no need to delete the prev data
            node_state.prop = true;
            node_state.buff = true;
            node_state.hier = true;

            CtStorageCache storage_cache;
            storage_cache.generate_cache(_pCtMainWin, nullptr/*all nodes*/, false/*for_xml*/);

            std::list<gint64> subnodes_list;

            // save nodes
            if ( CtExporting::NONESAVEAS == export_type or
                 CtExporting::ALL_TREE == export_type )
            {
                CtTreeIter ct_tree_iter = ct_tree_store.get_ct_iter_first();
                while (ct_tree_iter) {
                    const gint64 node_id = ct_tree_iter.get_node_id();
                    subnodes_list.push_back(node_id);
                    if (not _nodes_to_multifile(&ct_tree_iter,
                                                dir_path / std::to_string(node_id),
                                                error,
                                                &storage_cache,
                                                node_state,
                                                export_type,
                                                pExpoMasterReassign,
                                                start_offset,
                                                end_offset))
                    {
                        return false;
                    }
                    ++ct_tree_iter;
                }
            }
            else {
                CtTreeIter ct_tree_iter = _pCtMainWin->curr_tree_iter();
                const gint64 node_id = ct_tree_iter.get_node_id();
                subnodes_list.push_back(node_id);
                if (not _nodes_to_multifile(&ct_tree_iter,
                                            dir_path / std::to_string(node_id),
                                            error,
                                            &storage_cache,
                                            node_state,
                                            export_type,
                                            pExpoMasterReassign,
                                            start_offset,
                                            end_offset))
                {
                    return false;
                }
            }

            // save list of subnodes
            Glib::file_set_contents(Glib::build_filename(dir_path.string(), SUBNODES_LST),
                                    str::join_numbers(subnodes_list, ","));
        }
        else {
            // or need just update some info
            CtStorageCache storage_cache;
            storage_cache.generate_cache(_pCtMainWin, &syncPending, false/*for_xml*/);

            // update bookmarks
            if (syncPending.bookmarks_to_write) {
                _write_bookmarks_to_disk(ct_tree_store.bookmarks_get());
            }
            // update changed nodes
            const std::list<std::pair<CtTreeIter, CtStorageNodeState>> nodes_to_write = CtStorageControl::get_sorted_by_level_nodes_to_write(
                &_pCtMainWin->get_tree_store(), syncPending.nodes_to_write_dict);
            // at the time of saving, an embedded file could be cut and pasted from one node text buffer to another
            // so only after all the nodes are saved we can remove the files that belong to a node and are no longer referenced
            std::list<fs::path> embFiles_referenced;
            bool any_hier{false};
            for (const std::pair<CtTreeIter, CtStorageNodeState>& node_pair : nodes_to_write) {
                const CtTreeIter& ct_tree_iter = node_pair.first;
                const CtStorageNodeState& node_state = node_pair.second;
                const fs::path curr_node_dirpath = _get_node_dirpath(ct_tree_iter);
                if (not _nodes_to_multifile(&ct_tree_iter,
                                            curr_node_dirpath,
                                            error,
                                            &storage_cache,
                                            node_state,
                                            export_type,
                                            pExpoMasterReassign,
                                            0,
                                            -1))
                {
                    return false;
                }
                if (not any_hier and node_state.hier) {
                    any_hier = true;
                }
                if (_pCtConfig->embfileMFNameOnDisk) {
                    for (CtAnchoredWidget* pAnchoredWidget : ct_tree_iter.get_anchored_widgets_fast()) {
                        if (CtAnchWidgType::ImageEmbFile == pAnchoredWidget->get_type()) {
                            auto pCtImageEmbFile = dynamic_cast<CtImageEmbFile*>(pAnchoredWidget);
                            embFiles_referenced.push_back(curr_node_dirpath / pCtImageEmbFile->get_file_name());
                            //spdlog::debug("++ referenced {}/{}", curr_node_dirpath.c_str(), pCtImageEmbFile->get_file_name().c_str());
                        }
                    }
                }
            }
            if (not syncPending.nodes_to_rm_set.empty()) {
                // remove nodes and their sub nodes
                _already_queued_for_removal.clear();
                for (const gint64 node_id : syncPending.nodes_to_rm_set) {
                    _remove_disk_node_with_children(node_id);
                }
                if (not any_hier) {
                    any_hier = true;
                }
            }
            // remove no longer referenced embedded files
            for (const std::pair<CtTreeIter, CtStorageNodeState>& node_pair : nodes_to_write) {
                const CtTreeIter& ct_tree_iter = node_pair.first;
                const fs::path curr_node_dirpath = _get_node_dirpath(ct_tree_iter);
                for (const fs::path& filepath : fs::get_dir_entries(curr_node_dirpath)) {
                    if (fs::is_regular_file(filepath)) {
                        const fs::path filename = filepath.filename();
                        if (filename != NODE_XML and
                            filename != SUBNODES_LST and
                            not CtStrUtil::is_256sum(filename.stem()) and
                            embFiles_referenced.end() == std::find(embFiles_referenced.begin(), embFiles_referenced.end(), filepath))
                        {
                            spdlog::debug("-- rm {} as not referenced", filepath.c_str());
                            fs::remove(filepath);
                        }
                    }
                }
            }
            if (any_hier) {
                // full tree hierarchy verification needed
                _verify_update_hierarchy(nullptr/*ct_tree_iter_parent*/, _dir_path);
            }
        }
        return true;
    }
    catch (std::exception& e) {
        error = e.what();
        return false;
    }
    catch (Glib::Exception& e) {
        // glibmm < 2.68: Glib::Exception does not derive from std::exception
        error = e.what();
        return false;
    }
}

void CtStorageMultiFile::_verify_update_hierarchy(const CtTreeIter* ct_tree_iter_parent, const fs::path& dir_path)
{
    std::list<gint64> subnodes_list;

    CtTreeIter ct_tree_iter = ct_tree_iter_parent ? ct_tree_iter_parent->first_child() : _pCtMainWin->get_tree_store().get_ct_iter_first();

    while (ct_tree_iter) {
        const gint64 node_id = ct_tree_iter.get_node_id();
        const fs::path child_dir_path = dir_path / std::to_string(node_id);

        if (fs::is_directory(child_dir_path)) {
            subnodes_list.push_back(node_id);
            _verify_update_hierarchy(&ct_tree_iter, child_dir_path);
        }
        else {
            // The tree says this node lives here but its directory is missing: the node
            // may have been reallocated at load (its physical dir kept a stale name) or
            // its dir may have been lost externally. Listing it would create a dangling
            // reference that crashes at the next startup, so skip it (and its subtree).
            // The node's on-disk dir, if any, is recovered as an orphan at the next open.
            // Note: do NOT try to move a same-named dir found elsewhere on disk into
            // place here - with duplicated dir names that search can grab the physical
            // dir of another loaded node, silently relocating its content under the
            // wrong parent. (Nodes moved in the tree are already handled at write time
            // by _nodes_to_multifile.)
            spdlog::error("!! subnodes.lst omitting node {} : no directory at {}", node_id, child_dir_path.string());
        }

        ++ct_tree_iter;
    }

    const fs::path path_subnodes_lst = dir_path / SUBNODES_LST;
    const std::string new_subnodes_lst = str::join_numbers(subnodes_list, ",");
    const std::string old_subnodes_lst = fs::is_regular_file(path_subnodes_lst) ? Glib::file_get_contents(path_subnodes_lst.string()) : "";
    if (new_subnodes_lst != old_subnodes_lst) {
        if (new_subnodes_lst.empty()) {
            fs::remove(path_subnodes_lst);
        }
        else {
            Glib::file_set_contents(path_subnodes_lst.string(), new_subnodes_lst);
        }
        spdlog::debug("'{}'->'{}'", old_subnodes_lst, new_subnodes_lst);
    }
}

bool CtStorageMultiFile::_found_node_dirpath(const fs::path& node_id, const fs::path parent_path, fs::path& hierarchical_path) const
{
    const std::list<fs::path> dir_entries = fs::get_dir_entries(parent_path);
    for (const fs::path& curr_path : dir_entries) {
        if (fs::is_directory(curr_path)) {
            if (curr_path.filename() == node_id) {
                hierarchical_path = curr_path;
                return true;
            }
            if (_found_node_dirpath(node_id, curr_path, hierarchical_path)) {
                return true;
            }
        }
    }
    return false;
}

fs::path CtStorageMultiFile::_get_node_dirpath(const CtTreeIter& ct_tree_iter) const
{
    fs::path hierarchical_path{std::to_string(ct_tree_iter.get_node_id())};
    CtTreeIter father_iter = ct_tree_iter.parent();
    while (father_iter) {
        hierarchical_path = fs::path{std::to_string(father_iter.get_node_id())} / hierarchical_path;
        father_iter = father_iter.parent();
    }
    return _dir_path / hierarchical_path;
}

fs::path CtStorageMultiFile::get_embedded_filepath(const CtTreeIter& ct_tree_iter, const std::string& filename) const
{
    return _get_node_dirpath(ct_tree_iter) / filename;
}

void CtStorageMultiFile::_remove_disk_node_with_children(const gint64 node_id)
{
    // the nodes must be passed to the BackupEncrypt thread from the leaves towards the root
    // so all can rotate in the backups
    std::function<void(const fs::path& curr_node_dirpath)> f_iterative_queue_nodes_for_removal;
    f_iterative_queue_nodes_for_removal = [&](const fs::path& curr_node_dirpath){
        const gint64 curr_node_id = CtStrUtil::gint64_from_gstring(curr_node_dirpath.filename().c_str());
        if (_already_queued_for_removal.find(curr_node_id) != _already_queued_for_removal.end()) {
            // already processed
            return;
        }
        // first process the subnodes
        for (const fs::path& node_dirpath : CtStorageMultiFile::get_child_nodes_dirs(curr_node_dirpath)) {
            f_iterative_queue_nodes_for_removal(node_dirpath);
        }
        // eventually process myself
        auto pBackupEncryptData = std::make_shared<CtBackupEncryptData>();
        pBackupEncryptData->backupType = CtBackupType::MultiFile;
        pBackupEncryptData->needEncrypt = false;
        pBackupEncryptData->file_path = _dir_path.string();
        pBackupEncryptData->main_backup = curr_node_dirpath.string();
        pBackupEncryptData->p_mod_time = nullptr;
        _pCtMainWin->get_ct_storage()->backupEncryptDEQueue.push_back(pBackupEncryptData);
        _already_queued_for_removal.insert(curr_node_id);
    };
    fs::path node_dirpath;
    if (_found_node_dirpath(std::to_string(node_id), _dir_path, node_dirpath) and not node_dirpath.empty()) {
        f_iterative_queue_nodes_for_removal(node_dirpath);
    }
}

void CtStorageMultiFile::_write_bookmarks_to_disk(const std::list<gint64>& bookmarks_list)
{
    const fs::path bookmarks_filepath = _dir_path / BOOKMARKS_LST;
    (void)fs::remove(bookmarks_filepath);
    if (not bookmarks_list.empty()) {
        Glib::file_set_contents(bookmarks_filepath.string(),
                                str::join_numbers(bookmarks_list, ","));
    }
}

void CtStorageMultiFile::_nodes_to_multifile_restore_from_before_save(const CtExporting export_type,
                                                                      const fs::path& dir_before_save,
                                                                      const fs::path& dir_path)
{
    if (CtExporting::NONESAVE != export_type) {
        return;
    }
    // restore from BEFORE_SAVE
    for (const fs::path& file_from : fs::get_dir_entries(dir_before_save)) {
        if (fs::is_regular_file(file_from)) {
            const fs::path name_from = file_from.filename();
            const fs::path file_to = dir_path / name_from;
            fs::move_file(file_from, file_to);
        }
    }
}

void CtStorageMultiFile::_hier_try_move_existing_node_to_path(const fs::path& dir_path_to)
{
    const fs::path dir_name = dir_path_to.filename();
    fs::path dir_path_from;
    std::function<void(const fs::path parent_path)> f_find_dir_from = [&](const fs::path parent_path){
        for (const fs::path& p : fs::get_dir_entries(parent_path)) {
            if (not dir_path_from.empty()) {
                return;
            }
            if (fs::is_directory(p)) {
                if (p.filename() == dir_name) {
                    dir_path_from = p;
                }
                else {
                    f_find_dir_from(p);
                }
            }
        }
    };
    f_find_dir_from(_dir_path);
    if (not dir_path_from.empty()) {
        spdlog::debug("{} -> {}", dir_path_from.string(), dir_path_to.string());
        fs::move_file(dir_path_from, dir_path_to);
    }
}

bool CtStorageMultiFile::_nodes_to_multifile(const CtTreeIter* ct_tree_iter,
                                             const fs::path& dir_path,
                                             Glib::ustring& error,
                                             CtStorageCache* storage_cache,
                                             const CtStorageNodeState& node_state,
                                             const CtExporting export_type,
                                             const std::map<gint64, gint64>* pExpoMasterReassign/*= nullptr*/,
                                             const int start_offset/*= 0*/,
                                             const int end_offset/*=-1*/)
{
    if (CtExporting::NONESAVE == export_type and
        node_state.hier and
        node_state.is_update_of_existing and
        not fs::is_directory(dir_path))
    {
        _hier_try_move_existing_node_to_path(dir_path);
    }
    if (not fs::is_directory(dir_path) and
        g_mkdir(dir_path.c_str(), 0755) < 0)
    {
        error = Glib::ustring{"!! mkdir "} + dir_path.string();
        return false;
    }
    if (node_state.buff or node_state.prop) {
        fs::path dir_before_save;
        if (CtExporting::NONESAVE == export_type) {
            // create folder of previous node.xml and 256sum named widgets
            // (if 256sum not changed, won't re-save but move over)
            dir_before_save = dir_path / BEFORE_SAVE;
            if (fs::is_directory(dir_before_save)) {
                (void)fs::remove_all(dir_before_save);
            }
            if (g_mkdir(dir_before_save.c_str(), 0755) < 0) {
                error = Glib::ustring{"!! mkdir "} + dir_before_save.string();
                return false;
            }
            for (const fs::path& file_from : fs::get_dir_entries(dir_path)) {
                if (fs::is_regular_file(file_from)) {
                    const fs::path name_from = file_from.filename();
                    const bool do_move = _pCtConfig->embfileMFNameOnDisk ?
                        (name_from == NODE_XML or CtStrUtil::is_256sum(name_from.stem())) : (name_from != SUBNODES_LST);
                    if (do_move) {
                        const fs::path file_to = dir_before_save / name_from;
                        fs::move_file(file_from, file_to);
                    }
                }
            }
        }
        {
            xmlpp::Document xml_doc_node;
            xml_doc_node.create_root_node(CtConst::APP_NAME);

            (void)CtStorageXmlHelper{_pCtMainWin}.node_to_xml(
                ct_tree_iter,
                xml_doc_node.get_root_node(),
                dir_path.string()/*multifile_dir*/,
                storage_cache,
                export_type,
                pExpoMasterReassign,
                start_offset,
                end_offset
            );

            // write file
            const std::string xml_filepath = Glib::build_filename(dir_path.string(), NODE_XML);
            xml_doc_node.write_to_file_formatted(xml_filepath);

            // parse back
            try {
                std::unique_ptr<xmlpp::DomParser> parser = CtStorageXml::get_parser(xml_filepath);
            }
            catch (std::exception& ex) {
                error = fmt::format("parse {} after write: {}", xml_filepath, ex.what());
                _nodes_to_multifile_restore_from_before_save(export_type, dir_before_save, dir_path);
                return false;
            }
            catch (Glib::Exception& ex) {
                error = fmt::format("parse {} after write: {}", xml_filepath, ex.what().raw());
                _nodes_to_multifile_restore_from_before_save(export_type, dir_before_save, dir_path);
                return false;
            }
        }
        if (CtExporting::NONESAVE == export_type) {
            auto pBackupEncryptData = std::make_shared<CtBackupEncryptData>();
            pBackupEncryptData->backupType = CtBackupType::MultiFile;
            pBackupEncryptData->needEncrypt = false;
            pBackupEncryptData->file_path = _dir_path.string();
            pBackupEncryptData->main_backup = dir_before_save.string();
            pBackupEncryptData->p_mod_time = nullptr;
            _pCtMainWin->get_ct_storage()->backupEncryptDEQueue.push_back(pBackupEncryptData);
        }
    }
    // subnodes?
    if (CtExporting::NONESAVE != export_type and
        CtExporting::CURRENT_NODE != export_type and
        CtExporting::SELECTED_TEXT != export_type)
    {
        CtTreeIter ct_tree_iter_child = ct_tree_iter->first_child();
        if (ct_tree_iter_child) {

            std::list<gint64> subnodes_list;

            while (true) {
                const gint64 node_id = ct_tree_iter_child.get_node_id();
                subnodes_list.push_back(node_id);
                if (not _nodes_to_multifile(&ct_tree_iter_child,
                                            dir_path / std::to_string(node_id),
                                            error,
                                            storage_cache,
                                            node_state,
                                            export_type,
                                            pExpoMasterReassign,
                                            start_offset,
                                            end_offset))
                {
                    return false;
                }
                ++ct_tree_iter_child;
                if (not ct_tree_iter_child) {
                    break;
                }
            }

            // save list of subnodes
            Glib::file_set_contents(Glib::build_filename(dir_path.string(), SUBNODES_LST),
                                    str::join_numbers(subnodes_list, ","));
        }
    }
    return true;
}

/*static*/std::string CtStorageMultiFile::save_blob(const std::string& rawBlob,
                                                    const std::string& dir_path,
                                                    const std::string& file_ext)
{
#if GTKMM_MAJOR_VERSION >= 4
    const std::string sha256sum = Glib::Checksum::compute_checksum(Glib::Checksum::Type::SHA256, rawBlob);
#else
    const std::string sha256sum = Glib::Checksum::compute_checksum(Glib::Checksum::ChecksumType::CHECKSUM_SHA256, rawBlob);
#endif
    const std::string sha256sum_ext = sha256sum + file_ext;
    const std::string filepath = Glib::build_filename(dir_path, sha256sum_ext);
    if (not Glib::file_test(filepath, Glib::FILE_TEST_IS_REGULAR)) {
        const std::string filepath_before = Glib::build_filename(dir_path, BEFORE_SAVE, sha256sum_ext);
        if (Glib::file_test(filepath_before, Glib::FILE_TEST_IS_REGULAR)) {
            fs::move_file(filepath_before, filepath);
        }
        else {
            Glib::file_set_contents(filepath, rawBlob);
        }
    }
    return sha256sum;
}

/*static*/bool CtStorageMultiFile::read_blob(const std::string& dir_path,
                                             const std::string& sha256sum,
                                             std::string& rawBlob)
{
    try {
        Glib::Dir gdir{dir_path};
        std::list<std::string> dir_entries{gdir.begin(), gdir.end()};
        for (const std::string& filename : dir_entries) {
            if (str::startswith(filename, sha256sum)) {
                rawBlob = Glib::file_get_contents(Glib::build_filename(dir_path, filename));
                return true;
            }
        }
    }
    catch (Glib::Error& error) {
        spdlog::error("{} {}", __FUNCTION__, std::string(error.what()));
    }
    return false;
}

/*static*/std::list<fs::path> CtStorageMultiFile::get_child_nodes_dirs(const fs::path& dir_path)
{
    std::list<fs::path> ret_list;
    const fs::path subnodes_filepath = dir_path / SUBNODES_LST;
    if (fs::is_regular_file(subnodes_filepath)) {
        const std::string subnodes_csv = Glib::file_get_contents(subnodes_filepath.string());
        for (const gint64 nodeId : CtStrUtil::gstring_split_to_int64(subnodes_csv.c_str(), ",")) {
            ret_list.push_back(dir_path / std::to_string(nodeId));
        }
    }
    return ret_list;
}

void CtStorageMultiFile::_rewrite_node_xml_unique_id(const fs::path& node_xml_path, const gint64 new_id)
{
    // throws on parse error: caller decides how to handle a node.xml that won't parse
    std::unique_ptr<xmlpp::DomParser> pParser = CtStorageXml::get_parser(node_xml_path);
    xmlpp::Node* xml_node = pParser->get_document()->get_root_node()->get_first_child("node");
    auto xml_element = dynamic_cast<xmlpp::Element*>(xml_node);
    if (not xml_element) {
        throw std::runtime_error(std::string{"missing node element in "} + node_xml_path.string());
    }
    xml_element->set_attribute("unique_id", std::to_string(new_id));
    pParser->get_document()->write_to_file_formatted(node_xml_path.string());
}

gint64 CtStorageMultiFile::_read_node_xml_unique_id(const fs::path& node_xml_path)
{
    // throws on parse error: caller decides how to handle a node.xml that won't parse
    std::unique_ptr<xmlpp::DomParser> pParser = CtStorageXml::get_parser(node_xml_path);
    xmlpp::Node* xml_node = pParser->get_document()->get_root_node()->get_first_child("node");
    auto xml_element = dynamic_cast<xmlpp::Element*>(xml_node);
    if (not xml_element) {
        throw std::runtime_error(std::string{"missing node element in "} + node_xml_path.string());
    }
    return CtStrUtil::gint64_from_gstring(xml_element->get_attribute_value("unique_id").c_str());
}

gint64 CtStorageMultiFile::_recover_orphans_on_disk()
{
    try {
        auto f_is_node_dirname = [](const std::string& name)->bool{
            if (name.empty()) return false;
            for (const char c : name) {
                if (c < '0' or c > '9') return false;
            }
            return true;
        };
        auto f_id_of = [](const fs::path& node_dir)->gint64{
            return CtStrUtil::gint64_from_gstring(node_dir.filename().c_str());
        };

        // 1. collect the node dirs actually reachable from the root via subnodes.lst
        //    (these are the ones the normal loader will walk into and load)
        std::set<std::string> reachable_paths;
        std::set<gint64> reachable_ids;
        std::function<void(const fs::path&)> f_walk_reachable = [&](const fs::path& d){
            for (const fs::path& child : CtStorageMultiFile::get_child_nodes_dirs(d)) {
                if (fs::is_directory(child) and reachable_paths.insert(child.string()).second) {
                    reachable_ids.insert(f_id_of(child));
                    f_walk_reachable(child);
                }
            }
        };
        f_walk_reachable(_dir_path);

        // 2. walk the whole on-disk tree: record the highest node id present (so new-node
        //    id allocation cannot collide with an unloaded dir) and collect orphaned node
        //    dirs (those with a node.xml but not reachable from the root)
        std::vector<fs::path> orphan_dirs;
        std::function<void(const fs::path&)> f_walk_all = [&](const fs::path& d){
            for (const fs::path& p : fs::get_dir_entries(d)) {
                if (not fs::is_directory(p)) continue;
                const std::string name = p.filename().string();
                if (name == BEFORE_SAVE) continue; // skip .before staging dirs
                if (f_is_node_dirname(name)) {
                    const gint64 id = f_id_of(p);
                    if (id > _max_node_id_on_disk) _max_node_id_on_disk = id;
                    if (reachable_paths.count(p.string()) == 0 and fs::is_regular_file(p / NODE_XML)) {
                        orphan_dirs.push_back(p);
                    }
                }
                f_walk_all(p);
            }
        };
        f_walk_all(_dir_path);

        // 3. keep only orphan roots: an orphan whose parent dir does not list it in its
        //    subnodes.lst (the top of an orphaned subtree). Moving a root moves its whole
        //    subtree, so nested orphans are handled implicitly.
        std::vector<fs::path> orphan_roots;
        for (const fs::path& orphan : orphan_dirs) {
            const gint64 oid = f_id_of(orphan);
            bool parent_lists{false};
            const fs::path parent_lst = orphan.parent_path() / SUBNODES_LST;
            if (fs::is_regular_file(parent_lst)) {
                const std::string csv = Glib::file_get_contents(parent_lst.string());
                for (const gint64 id : CtStrUtil::gstring_split_to_int64(csv.c_str(), ",")) {
                    if (id == oid) { parent_lists = true; break; }
                }
            }
            if (not parent_lists) orphan_roots.push_back(orphan);
        }

        if (_isDryRun or orphan_roots.empty()) {
            return static_cast<gint64>(orphan_roots.size());
        }
        spdlog::debug("recovery: {} orphan root(s) found on disk", orphan_roots.size());

        // 4. create the synthesized "Recovered Nodes" parent node (its id is guaranteed
        //    free: one past the highest id anywhere on disk)
        const gint64 recovered_parent_id = ++_max_node_id_on_disk;
        const fs::path recovered_dir = _dir_path / std::to_string(recovered_parent_id);
        if (g_mkdir(recovered_dir.c_str(), 0755) < 0) {
            spdlog::error("!! recovery: mkdir failed {}", recovered_dir.string());
            return 0;
        }
        {
            xmlpp::Document xml_doc;
            xml_doc.create_root_node(CtConst::APP_NAME);
            xmlpp::Element* p_node = xml_doc.get_root_node()->add_child("node");
            p_node->set_attribute("name", _("Recovered Nodes"));
            p_node->set_attribute("unique_id", std::to_string(recovered_parent_id));
            p_node->set_attribute("master_id", "0");
            p_node->set_attribute("prog_lang", CtConst::RICH_TEXT_ID);
            p_node->set_attribute("tags", "");
            p_node->set_attribute("readonly", "0");
            p_node->set_attribute("nosearch_me", "0");
            p_node->set_attribute("nosearch_ch", "0");
            p_node->set_attribute("custom_icon_id", "0");
            p_node->set_attribute("is_bold", "0");
            p_node->set_attribute("foreground", "");
            p_node->set_attribute("ts_creation", "0");
            p_node->set_attribute("ts_lastsave", "0");
            p_node->add_child("rich_text");
            xml_doc.write_to_file_formatted(Glib::build_filename(recovered_dir.string(), NODE_XML));
        }

        // ids already claimed by the loaded tree or by earlier recovered nodes
        std::set<gint64> used_ids = reachable_ids;
        used_ids.insert(recovered_parent_id);

        // depth-first fixer: normalize any node in a moved subtree whose on-disk id
        // (dir name) and node.xml unique_id disagree, or whose id collides with an
        // already-used id. Both cases get a fresh id on disk (rewrite node.xml
        // unique_id, rename dir) and the containing subnodes.lst is updated accordingly.
        // Normalizing the mismatch case matters: the loader takes the in-memory node id
        // from the node.xml unique_id, so a dir named differently is not at the path the
        // tree computes for that node, and any later hierarchy save would drop the
        // reference again (recovering it at every startup, forever).
        std::function<void(const fs::path&)> f_fix_subtree_ids = [&](const fs::path& node_dir){
            std::list<gint64> new_child_ids;
            bool changed{false};
            for (const fs::path& child : CtStorageMultiFile::get_child_nodes_dirs(node_dir)) {
                if (not fs::is_directory(child)) { changed = true; continue; } // drop dangling ref
                if (not fs::is_regular_file(child / NODE_XML)) { changed = true; continue; } // debris dir: not a node
                const gint64 cid = f_id_of(child);
                gint64 xcid = cid;
                bool xml_readable{true};
                try { xcid = _read_node_xml_unique_id(child / NODE_XML); }
                catch (std::exception& ex) {
                    xml_readable = false;
                    spdlog::error("!! recovery: {} unparsable: {}", child.string(), ex.what());
                }
                catch (Glib::Exception& ex) {
                    xml_readable = false;
                    spdlog::error("!! recovery: {} unparsable: {}", child.string(), ex.what().raw());
                }
                fs::path cur = child;
                gint64 final_cid = cid;
                if (xcid != cid or used_ids.count(cid) > 0 or used_ids.count(xcid) > 0) {
                    final_cid = ++_max_node_id_on_disk;
                    if (xml_readable) _rewrite_node_xml_unique_id(child / NODE_XML, final_cid);
                    const fs::path renamed = node_dir / std::to_string(final_cid);
                    fs::move_file(child, renamed);
                    cur = renamed;
                    changed = true;
                }
                used_ids.insert(final_cid);
                new_child_ids.push_back(final_cid);
                f_fix_subtree_ids(cur);
            }
            if (changed) {
                const fs::path lst = node_dir / SUBNODES_LST;
                if (new_child_ids.empty()) (void)fs::remove(lst);
                else Glib::file_set_contents(lst.string(), str::join_numbers(new_child_ids, ","));
            }
        };

        // 5. move each orphan root under Recovered Nodes, reassigning ids on collision
        //    or when the dir name and the node.xml unique_id disagree
        std::list<gint64> recovered_children_ids;
        for (const fs::path& orphan_root : orphan_roots) {
            try {
                const gint64 oid = f_id_of(orphan_root);
                gint64 xid = oid;
                bool xml_readable{true};
                try { xid = _read_node_xml_unique_id(orphan_root / NODE_XML); }
                catch (std::exception& ex) {
                    xml_readable = false;
                    spdlog::error("!! recovery: {} unparsable: {}", orphan_root.string(), ex.what());
                }
                catch (Glib::Exception& ex) {
                    xml_readable = false;
                    spdlog::error("!! recovery: {} unparsable: {}", orphan_root.string(), ex.what().raw());
                }
                gint64 final_id = oid;
                if (xid != oid or used_ids.count(oid) > 0 or used_ids.count(xid) > 0) {
                    final_id = ++_max_node_id_on_disk;
                    if (xml_readable) _rewrite_node_xml_unique_id(orphan_root / NODE_XML, final_id);
                }
                used_ids.insert(final_id);
                const fs::path dest = recovered_dir / std::to_string(final_id);
                fs::move_file(orphan_root, dest);
                f_fix_subtree_ids(dest);
                recovered_children_ids.push_back(final_id);
                spdlog::debug("recovery: {} -> {}", orphan_root.string(), dest.string());
            }
            catch (std::exception& ex) {
                spdlog::error("!! recovery failed for {} : {}", orphan_root.string(), ex.what());
            }
            catch (Glib::Exception& ex) {
                spdlog::error("!! recovery failed for {} : {}", orphan_root.string(), ex.what().raw());
            }
        }

        if (recovered_children_ids.empty()) {
            // nothing could be recovered: do not leave an empty Recovered Nodes behind
            (void)fs::remove_all(recovered_dir);
            return 0;
        }

        // 6. write the Recovered Nodes children list and link it into the root
        Glib::file_set_contents(Glib::build_filename(recovered_dir.string(), SUBNODES_LST),
                                str::join_numbers(recovered_children_ids, ","));
        std::list<gint64> root_ids;
        const fs::path root_lst = _dir_path / SUBNODES_LST;
        if (fs::is_regular_file(root_lst)) {
            const std::string csv = Glib::file_get_contents(root_lst.string());
            for (const gint64 id : CtStrUtil::gstring_split_to_int64(csv.c_str(), ",")) root_ids.push_back(id);
        }
        root_ids.push_back(recovered_parent_id);
        Glib::file_set_contents(root_lst.string(), str::join_numbers(root_ids, ","));

        // the user is notified by the visible "Recovered Nodes" node appearing in the
        // tree; we deliberately do NOT push a message through the load error/warning
        // channel, as that would raise a modal dialog on every load until the next save
        spdlog::info("recovery: recovered {} orphan root(s) into 'Recovered Nodes'", recovered_children_ids.size());
        return static_cast<gint64>(recovered_children_ids.size());
    }
    catch (std::exception& ex) {
        spdlog::error("!! _recover_orphans_on_disk: {}", ex.what());
        return 0;
    }
    catch (Glib::Exception& ex) {
        spdlog::error("!! _recover_orphans_on_disk: {}", ex.what().raw());
        return 0;
    }
}

bool CtStorageMultiFile::populate_treestore(const fs::path& dir_path, Glib::ustring& error)
{
    try {
        if (not fs::is_directory(dir_path)) {
            error = Glib::ustring{"missing "} + dir_path.string();
            return false;
        }
        _dir_path = dir_path;

        CtTreeStore& ct_tree_store = _pCtMainWin->get_tree_store();

        // load bookmarks
        const fs::path bookmarks_filepath = _dir_path / BOOKMARKS_LST;
        if (fs::is_regular_file(bookmarks_filepath)) {
            const std::string bookmarks_csv = Glib::file_get_contents(bookmarks_filepath.string());
            for (const auto nodeId : CtStrUtil::gstring_split_to_int64(bookmarks_csv.c_str(), ",")) {
                if (not _isDryRun) {
                    ct_tree_store.bookmarks_add(nodeId);
                }
            }
        }

        // scan the whole on-disk tree for the highest node id (so new-node id allocation
        // never collides with an unloaded/orphaned dir) and, unless this is a dry run,
        // recover any orphaned node dirs into a synthesized "Recovered Nodes" node before
        // the tree is built, so their content reappears instead of being lost
        _recover_orphans_on_disk();

        // load node tree
        // every non-shared loaded node is recorded here to fix duplicated unique_ids at
        // the end of the load: among the nodes sharing an id, the one whose dir name
        // matches the id keeps it (that is the physical dir the loader walks at the next
        // open), the others are given fresh ids
        struct LoadedNodeIdRecord {
            Gtk::TreeModel::iterator iter;
            gint64 orig_id;
            bool dir_matches_id;
        };
        std::vector<LoadedNodeIdRecord> loaded_nodes_id_records;
        std::list<CtTreeIter> nodes_shared_non_master;
        std::function<void(const fs::path&, const gint64, Gtk::TreeModel::iterator)> f_nodes_from_multifile;
        f_nodes_from_multifile = [&](const fs::path& nodedir, const gint64 sequence, Gtk::TreeModel::iterator parent_iter) {
            bool has_duplicated_id{false};
            bool is_shared_non_master{false};
            std::unique_ptr<xmlpp::DomParser> pParser;
            fs::path node_xml_path = nodedir / NODE_XML;
            bool parsingOk{false};
            try {
                pParser = CtStorageXml::get_parser(node_xml_path);
                parsingOk = true;
            }
            catch (std::exception& ex) {
                spdlog::error("parse {} : {} - trying first backup...", node_xml_path.string(), ex.what());
            }
            catch (Glib::Exception& ex) {
                spdlog::error("parse {} : {} - trying first backup...", node_xml_path.string(), ex.what().raw());
            }
            if (not parsingOk) {
                std::string first_backup_dir;
                CtStorageControl::get_first_backup_file_or_dir(first_backup_dir, _dir_path.string(), _pCtMainWin->get_ct_config());
                int missing_backup{0};
                for (int b = 0; b < 100; ++b) {
                    const fs::path curr_backup_dir = first_backup_dir + str::repeat(CtConst::CHAR_TILDE, b).raw();
                    if (fs::is_directory(curr_backup_dir)) {
                        missing_backup = 0;
                        spdlog::debug("backed up data, {} found", curr_backup_dir.string());
                        const fs::path backup_node_xml_path = curr_backup_dir / nodedir.filename() / NODE_XML;
                        try {
                            pParser = CtStorageXml::get_parser(backup_node_xml_path);
                            parsingOk = true;
                        }
                        catch (std::exception& ex) {
                            spdlog::error("parse {} : {} - trying backup {}...", node_xml_path.string(), ex.what(), b+2);
                        }
                        catch (Glib::Exception& ex) {
                            spdlog::error("parse {} : {} - trying backup {}...", node_xml_path.string(), ex.what().raw(), b+2);
                        }
                        if (parsingOk) {
                            if (fs::exists(node_xml_path)) {
                                fs::move_file(node_xml_path, node_xml_path.parent_path() / (node_xml_path.stem() + std::string{"_BAD.xml"}));
                            }
                            spdlog::debug("parse backed up data ok, copying {} -> {}", backup_node_xml_path.string(), node_xml_path.string());
                            fs::copy_file(backup_node_xml_path, node_xml_path);
                            if (error.empty()) error += _("A Restore From Backup Was Necessary For:");
                            error += "\n\n" + node_xml_path.string();
                            break;
                        }
                    }
                    else {
                        spdlog::debug("?? backed up data, {} missing", curr_backup_dir.string());
                        if (++missing_backup > 3) break;
                    }
                }
            }

            // All backups failed to load: skip the node's content and open it in read-only mode
            if (not parsingOk)
            {
                spdlog::error("node_xml_path: {} - Omiting file content", node_xml_path);
                try {
                    pParser = CtStorageXml::get_parser_header_only(node_xml_path);
                }
                catch (std::exception& ex) {
                    spdlog::error("node_xml_path: {} - unrecoverable, skipping node: {}", node_xml_path.string(), ex.what());
                    if (error.empty()) error += _("The Following Nodes Could Not Be Parsed:");
                    error += "\n" + node_xml_path.string();
                    return;
                }
                catch (Glib::Exception& ex) {
                    // glibmm < 2.68: Glib::Exception does not derive from std::exception;
                    // without this catch a dangling subnodes.lst entry would throw through
                    // the Gtk open signal handler, crashing (or hanging) the app
                    spdlog::error("node_xml_path: {} - unrecoverable, skipping node: {}", node_xml_path.string(), ex.what().raw());
                    if (error.empty()) error += _("The Following Nodes Could Not Be Parsed:");
                    error += "\n" + node_xml_path.string();
                    return;
                }
            }

            xmlpp::Node* xml_node = pParser->get_document()->get_root_node()->get_first_child("node");
            auto xml_element = static_cast<xmlpp::Element*>(xml_node);
            if (not xml_element) {
                spdlog::error("node_xml_path: {} - missing node element, skipping node", node_xml_path.string());
                if (error.empty()) error += _("The Following Nodes Could Not Be Parsed:");
                error += "\n" + node_xml_path.string();
                return;
            }
            Gtk::TreeModel::iterator new_iter = CtStorageXmlHelper{_pCtMainWin}.node_from_xml(
                xml_element,
                sequence,
                parent_iter,
                -1/*new_id*/,
                &has_duplicated_id,
                &is_shared_non_master,
                nullptr/*pImportedIdsRemap*/,
                _delayed_text_buffers,
                _isDryRun,
                nodedir.string());
            if (not _isDryRun and not is_shared_non_master) {
                const gint64 orig_id = ct_tree_store.to_ct_tree_iter(new_iter).get_node_id();
                loaded_nodes_id_records.push_back(LoadedNodeIdRecord{
                    new_iter,
                    orig_id,
                    nodedir.filename().string() == std::to_string(orig_id)});
            }
            if (is_shared_non_master and not _isDryRun) {
                nodes_shared_non_master.push_back(ct_tree_store.to_ct_tree_iter(new_iter));
            }
            gint64 child_sequence{0};
            for (const fs::path& subnode_dirpath : CtStorageMultiFile::get_child_nodes_dirs(nodedir)) {
                f_nodes_from_multifile(subnode_dirpath, ++child_sequence, new_iter);
            }
        };
        gint64 sequence{0};
        for (const fs::path& node_dirpath : CtStorageMultiFile::get_child_nodes_dirs(_dir_path)) {
            f_nodes_from_multifile(node_dirpath, ++sequence, Gtk::TreeModel::iterator{});
        }
        // fix duplicated ids by allocating new ids
        // new ids can be allocated only after the whole tree is parsed
        // note: node_id_get() alone is not enough to pick the fresh ids because during
        // load the storage is not yet attached to the main window, so its on-disk-max
        // check reads a null storage - use _max_node_id_on_disk directly here
        std::map<gint64, std::vector<LoadedNodeIdRecord*>> nodes_id_groups;
        for (LoadedNodeIdRecord& rec : loaded_nodes_id_records) {
            nodes_id_groups[rec.orig_id].push_back(&rec);
        }
        for (auto& group_pair : nodes_id_groups) {
            std::vector<LoadedNodeIdRecord*>& group = group_pair.second;
            if (group.size() < 2) continue;
            auto keeper_it = std::find_if(group.begin(), group.end(), [](const LoadedNodeIdRecord* rec){ return rec->dir_matches_id; });
            if (group.end() == keeper_it) keeper_it = group.begin();
            for (LoadedNodeIdRecord* rec : group) {
                if (rec == *keeper_it) continue;
                const gint64 fresh_id = std::max(ct_tree_store.node_id_get(), _max_node_id_on_disk + 1);
                ct_tree_store.to_ct_tree_iter(rec->iter).set_node_id(fresh_id);
                _max_node_id_on_disk = std::max(_max_node_id_on_disk, fresh_id);
            }
        }
        // populate shared non master nodes now that the master nodes
        // are in the tree
        for (CtTreeIter& ctTreeIter : nodes_shared_non_master) {
            CtNodeData nodeData{};
            ct_tree_store.get_node_data(ctTreeIter, nodeData, false/*loadTextBuffer*/);
            ct_tree_store.update_node_data(ctTreeIter, nodeData);
        }
        return true;
    }
    catch (std::exception& e) {
        error = e.what();
        return false;
    }
    catch (Glib::Exception& e) {
        // glibmm < 2.68: Glib::Exception does not derive from std::exception
        error = e.what();
        return false;
    }
}

void CtStorageMultiFile::import_nodes(const fs::path& dir_path, const Gtk::TreeModel::iterator& parent_iter)
{
    CtTreeStore& ct_tree_store = _pCtMainWin->get_tree_store();

    std::list<CtTreeIter> nodes_shared_non_master;
    std::map<gint64,gint64> imported_ids_remap;
    std::function<void(const fs::path&, const gint64 sequence, Gtk::TreeModel::iterator)> f_nodes_from_multifile;
    f_nodes_from_multifile = [&](const fs::path& nodedir, const gint64 sequence, Gtk::TreeModel::iterator parent_iter) {
        std::unique_ptr<xmlpp::DomParser> parser = CtStorageXml::get_parser(nodedir / NODE_XML);
        xmlpp::Node* xml_node = parser->get_document()->get_root_node()->get_first_child("node");
        auto xml_element = static_cast<xmlpp::Element*>(xml_node);
        bool is_shared_non_master{false};
        Gtk::TreeModel::iterator new_iter = CtStorageXmlHelper{_pCtMainWin}.node_from_xml(
            xml_element,
            sequence,
            parent_iter,
            ct_tree_store.node_id_get(),
            nullptr/*pHasDuplicatedId*/,
            &is_shared_non_master,
            &imported_ids_remap,
            _delayed_text_buffers,
            _isDryRun,
            nodedir.string());
        CtTreeIter new_ct_iter = ct_tree_store.to_ct_tree_iter(new_iter);
        new_ct_iter.pending_new_db_node();
        if (is_shared_non_master) {
            nodes_shared_non_master.push_back(ct_tree_store.to_ct_tree_iter(new_iter));
        }
        gint64 child_sequence{0};
        for (const fs::path& subnode_dirpath : CtStorageMultiFile::get_child_nodes_dirs(nodedir)) {
            f_nodes_from_multifile(subnode_dirpath, ++child_sequence, new_iter);
        }
    };
    gint64 sequence{0};
    for (const fs::path& node_dirpath : CtStorageMultiFile::get_child_nodes_dirs(dir_path)) {
        f_nodes_from_multifile(node_dirpath, ++sequence, ct_tree_store.to_ct_tree_iter(parent_iter));
    }
    // populate shared non master nodes now that the master nodes
    // are in the tree
    for (CtTreeIter& ctTreeIter : nodes_shared_non_master) {
        // the shared node master id is remapped after the import
        const gint64 origMasterId = ctTreeIter.get_node_shared_master_id();
        const auto it = imported_ids_remap.find(origMasterId);
        if (imported_ids_remap.end() == it) {
            spdlog::error("!! unexp missing master id {} from remap", origMasterId);
        }
        else {
            ctTreeIter.set_node_shared_master_id(it->second);
            CtNodeData nodeData{};
            ct_tree_store.get_node_data(ctTreeIter, nodeData, false/*loadTextBuffer*/);
            ct_tree_store.update_node_data(ctTreeIter, nodeData);
        }
    }
}

Glib::RefPtr<Gtk::TextBuffer> CtStorageMultiFile::get_delayed_text_buffer(const gint64 node_id,
                                                                          const std::string& syntax,
                                                                          std::list<CtAnchoredWidget*>& widgets) const
{
    if (_delayed_text_buffers.count(node_id) == 0) {
        spdlog::error("!! {} node_id {}", __FUNCTION__, node_id);
        return Glib::RefPtr<Gtk::TextBuffer>{};
    }
    std::shared_ptr<xmlpp::Document> node_buffer = _delayed_text_buffers[node_id];
    auto xml_element = dynamic_cast<xmlpp::Element*>(node_buffer->get_root_node()->get_first_child());
    const fs::path multifile_dir = _get_node_dirpath(_pCtMainWin->get_tree_store().get_node_from_node_id(node_id));
    auto ret_buffer = CtStorageXmlHelper{_pCtMainWin}.create_buffer_and_widgets_from_xml(xml_element, syntax, widgets, nullptr, -1, multifile_dir.string());
    if (ret_buffer) {
        _delayed_text_buffers.erase(node_id);
    }
    return ret_buffer;
}
