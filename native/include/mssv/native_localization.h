// TS3AudioBot contributors. Licensed under OSL-3.0.
// Native resource lookup, generated default strings and explicit per-owner culture.
#pragma once
#include "mssv/native_json.h"
#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
namespace mssv {
namespace native_localization_detail {
inline constexpr std::array<std::pair<std::string_view,std::string_view>,291> defaults{{
    {"_undocumented","This feature is not documented."},
    {"cmd_add_help","Adds a new song to the queue."},
    {"cmd_alias_add_help","Creates a new command alias."},
    {"cmd_alias_list_help","Lists all currently registered alias."},
    {"cmd_alias_remove_help","Removes an existing alias."},
    {"cmd_alias_show_help","Shows the implementation of the alias."},
    {"cmd_api_token_help","Generates an api token."},
    {"cmd_bot_avatar_clear_help","Clears the avatar of the bot."},
    {"cmd_bot_avatar_set_help","Sets an avatar for the bot"},
    {"cmd_bot_badges_help","Set your bot a badge. The badges string starts with 'overwolf=0:badges='"},
    {"cmd_bot_come_help","Moves the bot to your channel."},
    {"cmd_bot_commander_help","Gets the status of the channel commander mode."},
    {"cmd_bot_commander_off_help","Disables channel commander."},
    {"cmd_bot_commander_on_help","Enables channel commander."},
    {"cmd_bot_connect_template_help","Connects a new bot with the settings from the template name."},
    {"cmd_bot_connect_to_help","Connects a new bot to the given address."},
    {"cmd_bot_description_set_help","Sets the description of the bot."},
    {"cmd_bot_disconnect_help","Stop this bot instance."},
    {"cmd_bot_info_help","Gets various information about the bot."},
    {"cmd_bot_info_id_help","Gets the id of the current bot."},
    {"cmd_bot_list_help","Gets a list of all active bots."},
    {"cmd_bot_move_help","Moves the bot to you or a specified channel."},
    {"cmd_bot_name_help","Gives the bot a new name."},
    {"cmd_bot_save_help","Saves the configuration for the newly connected bot."},
    {"cmd_bot_setup_error","Bot setup failed. See logs for more details."},
    {"cmd_bot_setup_help","Sets all teamspeak rights for the bot to be fully functional."},
    {"cmd_bot_use_help","Switches the context to the requested bot."},
    {"cmd_clear_help","Removes all songs from the current playlist."},
    {"cmd_eval_help","Executes a given command or string"},
    {"cmd_getmy_all_help","Gets all information about you."},
    {"cmd_getmy_channel_help","Gets your channel id you are currently in."},
    {"cmd_getmy_dbid_help","Gets your database id."},
    {"cmd_getmy_id_help","Gets your id."},
    {"cmd_getmy_name_help","Gets your nickname."},
    {"cmd_getmy_uid_help","Gets your unique id."},
    {"cmd_getuser_all_byid_help","Gets all information about a user, searching with his id."},
    {"cmd_getuser_all_byname_help","Gets all information of a user, searching with his name."},
    {"cmd_getuser_channel_byid_help","Gets the channel id a user is currently in, searching with his id."},
    {"cmd_getuser_dbid_byid_help","Gets the database id of a user, searching with his id."},
    {"cmd_getuser_id_byname_help","Gets the id of a user, searching with his name."},
    {"cmd_getuser_name_bydbid_help","Gets the user name by dbid, searching with his database id."},
    {"cmd_getuser_name_byid_help","Gets the nickname of a user, searching with his id."},
    {"cmd_getuser_uid_bydbid_help","Gets the unique id of a user, searching with his database id."},
    {"cmd_getuser_uid_byid_help","Gets the unique id of a user, searching with his id."},
    {"cmd_help_error_ambiguous_command","Requested command is ambiguous between: {0}"},
    {"cmd_help_error_no_further_subfunctions","The command has no further subfunctions after {0}"},
    {"cmd_help_error_no_matching_command","No matching command found! Try !help to get a list of all commands."},
    {"cmd_help_error_unknown_error","Seems like something went wrong. No help can be shown for this command path."},
    {"cmd_help_header","========= Welcome to the TS3AudioBot =========\nIf you need any help with a special command use !help <commandName>.\nHere are all possible commands:"},
    {"cmd_help_help","Shows all commands or detailed help about a specific command."},
    {"cmd_help_info_contains_subfunctions","The command contains the following subfunctions: {0}"},
    {"cmd_history_add_help","<id> Adds the song with <id> to the queue"},
    {"cmd_history_clean_confirm_clean","Do want to clean the history file now? "},
    {"cmd_history_clean_help","Cleans up the history file for better startup performance."},
    {"cmd_history_clean_removedefective_confirm_clean","Do want to remove all defective links file now?"},
    {"cmd_history_clean_removedefective_help","Checks for all links in the history which cannot be opened anymore and removes them."},
    {"cmd_history_delete_confirm","Do you really want to delete the entry \"{0}\"\nwith the id {1}?"},
    {"cmd_history_delete_help","<id> Removes the entry with <id> from the history"},
    {"cmd_history_from_help","Gets the last <count> songs from the user with the given <user-dbid>"},
    {"cmd_history_id_last","{0} is the currently highest song id."},
    {"cmd_history_id_next","{0} will be the next song id."},
    {"cmd_history_id_string_help","(last|next) Gets the highest|next song id"},
    {"cmd_history_id_uint_help","<id> Displays all saved informations about the song with <id>"},
    {"cmd_history_last_help","Plays the last song again"},
    {"cmd_history_last_int_help","<count> Gets the last <count> played songs."},
    {"cmd_history_last_is_empty","There is no song in the history."},
    {"cmd_history_play_help","<id> Playes the song with <id>"},
    {"cmd_history_rename_help","<id> <name> Sets the name of the song with <id> to <name>"},
    {"cmd_history_rename_invalid_name","The new name must not be empty or only whitespaces."},
    {"cmd_history_till_DateTime_help","<date> Gets all songs played until <date>."},
    {"cmd_history_till_string_help","<name> Any of those desciptors: (hour|today|yesterday|week)"},
    {"cmd_history_title_help","Gets all songs which title contains <string>"},
    {"cmd_if_help","Conditionally executes subcommands."},
    {"cmd_if_unknown_operator","Unknown comparison operator."},
    {"cmd_info_help","Show's a small summary of the current playlist and queue status."},
    {"cmd_json_merge_help","Allows you to combine multiple JsonResults into one"},
    {"cmd_jump_help","Jumps to the requested index in the current queue and starts playing."},
    {"cmd_kickme_help","Guess what?"},
    {"cmd_kickme_missing_permission","I'm not strong enough, master!"},
    {"cmd_link_help","Gets a link to the origin of the current song."},
    {"cmd_list_add_help","<id> Adds a link to your private playlist from the history by <id>."},
    {"cmd_list_clear_help","Clears a playlist."},
    {"cmd_list_delete_cannot_delete_others_playlist","You are not allowed to delete others playlists."},
    {"cmd_list_delete_confirm","Do you really want to delete the playlist \"{0}\"?"},
    {"cmd_list_delete_help","<name> Deletes the playlist with the name <name>. You can only delete playlists which you also have created. Admins can delete every playlist."},
    {"cmd_list_get_help","<link> Imports a playlist form an other platform like youtube etc."},
    {"cmd_list_item_delete_help","<index> Removes the item at <index>."},
    {"cmd_list_item_move_help","<from> <to> Moves a item in a playlist <from> <to> position."},
    {"cmd_list_item_name_help","Renames an item."},
    {"cmd_list_list_help","Displays all available playlists from all users."},
    {"cmd_list_load_help","Opens a playlist to be editable for you. This replaces your current worklist with the opened playlist."},
    {"cmd_list_load_response","Loaded \"{0}\" with {1} songs."},
    {"cmd_list_merge_help","Appends another playlist to yours."},
    {"cmd_list_name_help","Displays the name of the playlist you are currently working on."},
    {"cmd_list_play_help","Replaces the current freelist with your workinglist and plays from the beginning."},
    {"cmd_list_queue_help","Appends your playlist to the freelist."},
    {"cmd_list_save_help","Stores your current workinglist to disk."},
    {"cmd_list_show_header","Playlist: \"{0}\" with {1} songs."},
    {"cmd_list_show_help","<name> Displays all songs currently in the playlists with the name <name>"},
    {"cmd_next_help","Plays the next song in the playlist."},
    {"cmd_parse_command_help","Displays the AST of the requested command."},
    {"cmd_pause_help","Well, pauses the song. Undo with !play."},
    {"cmd_play_help","Automatically tries to decide whether the link is a special resource (like youtube) or a direct resource (like ./hello.mp3) and starts it."},
    {"cmd_plugin_list_help","Lists all found plugins."},
    {"cmd_plugin_load_help","Unloads a plugin."},
    {"cmd_plugin_unload_help","Unloads a plugin."},
    {"cmd_pm_help","Requests a private session with the ServerBot so you can be intimate."},
    {"cmd_pm_hi","Hi {0}"},
    {"cmd_pm_user_help","Writes a message to a particular user."},
    {"cmd_previous_help","Plays the previous song in the playlist."},
    {"cmd_print_help","Lets you format multiple parameter to one."},
    {"cmd_queue_help","Displays the current play queue."},
    {"cmd_quit_confirm","Do you really want to quit?"},
    {"cmd_quit_help","Closes the TS3AudioBot application."},
    {"cmd_quiz_help","Shows the quizmode status."},
    {"cmd_quiz_off_help","Disable to show the songnames again."},
    {"cmd_quiz_off_no_cheating","No cheating! Everybody has to see it!"},
    {"cmd_quiz_on_help","Enable to hide the songnames and let your friends guess the title."},
    {"cmd_random_help","Gets whether or not to play playlists in random order."},
    {"cmd_random_off_help","Disables random playlist playback"},
    {"cmd_random_on_help","Enables random playlist playback"},
    {"cmd_random_seed_help","Gets the unique seed for a certain playback order"},
    {"cmd_random_seed_int_help","Sets the unique seed for a certain playback order"},
    {"cmd_random_seed_only_letters_allowed","Only letters allowed."},
    {"cmd_random_seed_string_help","Sets the unique seed for a certain playback order"},
    {"cmd_repeat_all_help","Repeats the entire playlist."},
    {"cmd_repeat_help","Gets the current repeat mode."},
    {"cmd_repeat_info_all","Repeating the playlist."},
    {"cmd_repeat_info_off","Not repeating."},
    {"cmd_repeat_info_one","Repeating a single song."},
    {"cmd_repeat_off_help","Disables repeating."},
    {"cmd_repeat_one_help","Repeats a single song."},
    {"cmd_rights_can_help","Returns the subset of allowed commands the caller (you) can execute."},
    {"cmd_rights_reload_error_parsing_file","Error while parsing file, see log for more details."},
    {"cmd_rights_reload_help","Reloads the rights configuration from file."},
    {"cmd_rng_help","Gets a random number."},
    {"cmd_rng_value_must_be_positive","Value must be 0 or positive."},
    {"cmd_search_header","Found the following songs. Use \"{0}\" to play. Use \"{1}\" to queue."},
    {"cmd_search_no_result","Found no results for this query."},
    {"cmd_seek_help","Jumps to a timemark within the current song."},
    {"cmd_seek_invalid_format","The time was not in a correct format, see !help seek for more information."},
    {"cmd_seek_out_of_range","The point of time is not within the song length."},
    {"cmd_select_help","Selects a song from a previous search and plays it."},
    {"cmd_settings_bot_reload_help","Reloads the bot template configuration from the file."},
    {"cmd_settings_copy_help","Duplicates a bot template with a new name."},
    {"cmd_settings_create_help","Creates a new bot template."},
    {"cmd_settings_delete_help","Deletes a bot template."},
    {"cmd_settings_empty_usage","Please specify a key. E.g {0}"},
    {"cmd_settings_get_help","Gets a value from the bot settings."},
    {"cmd_settings_global_get_help","Gets a value from the core settings."},
    {"cmd_settings_global_set_help","Set a value from the core settings."},
    {"cmd_settings_help","Provides get/set methods to change the settings."},
    {"cmd_settings_help_help","Get the desciption for a setting."},
    {"cmd_settings_reload_help","Reloads the core configuration from the file."},
    {"cmd_settings_set_help","Sets a value from the bot settings."},
    {"cmd_song_help","Tells you the name of the current song."},
    {"cmd_song_position_help","Gets the length and position of the current track."},
    {"cmd_stop_help","Stops the current song."},
    {"cmd_subscribe_channel_help","Adds your current channel to the music playback."},
    {"cmd_subscribe_client_help","Subscribes the specified client to listen from anywhere"},
    {"cmd_subscribe_help","Lets you hear the music independent from the channel you are in."},
    {"cmd_subscribe_tempchannel_help","Adds your current channel to the music playback."},
    {"cmd_take_help","Take a substring from a string."},
    {"cmd_take_not_enough_arguements","Not enough arguments to take."},
    {"cmd_unsubscribe_channel_help","Removes your current channel from the music playback."},
    {"cmd_unsubscribe_client_help","Unsubscribes the specified client to listen from anywhere."},
    {"cmd_unsubscribe_help","Only lets you hear the music in active channels again."},
    {"cmd_unsubscribe_temporary_help","Clears all temporary targets."},
    {"cmd_version_help","Gets the current build version."},
    {"cmd_volume_current","Current volume: {0}"},
    {"cmd_volume_help","Sets the volume level of the music."},
    {"cmd_volume_high_volume_confirm","Careful you are requesting a very high volume! Do you want to apply this?"},
    {"cmd_volume_is_limited","The volume level must be between {0} and {1}"},
    {"cmd_volume_missing_high_volume_permission","You are not allowed to set higher volumes."},
    {"cmd_volume_parse_error","The new volume could not be parsed"},
    {"cmd_whisper_all_help","Set how to send music."},
    {"cmd_whisper_group_help","Set a specific teamspeak whisper group."},
    {"cmd_whisper_group_missing_target","This type requires an additional target."},
    {"cmd_whisper_group_superfluous_target","This type does not take an additional target."},
    {"cmd_whisper_list_header","Currently targeting:"},
    {"cmd_whisper_list_help","Set how to send music."},
    {"cmd_whisper_list_target_none","Nowhere!"},
    {"cmd_whisper_list_target_voice","This channel via voice!"},
    {"cmd_whisper_list_target_whisper_channel","Channel"},
    {"cmd_whisper_list_target_whisper_clients","Clients"},
    {"cmd_whisper_list_target_whispergroup","A whisper group {0} {1} ({2})!"},
    {"cmd_whisper_off_help","Enables normal voice mode."},
    {"cmd_whisper_subscription_help","Enables default whisper subscription mode."},
    {"cmd_xecute_help","Evaluates all parameter."},
    {"cmd_yt_help","Plays the song from the given link"},
    {"error_bot_does_not_exist","This bot does not exist."},
    {"error_call_error","Error: {0}"},
    {"error_call_unexpected_error","An unexpected error occurred: {0}"},
    {"error_cmd_at_least_four_argument","Need at least four arguments to evaluate."},
    {"error_cmd_at_least_n_arguments","Need at least {0} arguments to evaluate."},
    {"error_cmd_at_least_one_argument","Need at least one argument to evaluate."},
    {"error_cmd_at_least_three_argument","Need at least three arguments to evaluate."},
    {"error_cmd_at_least_two_argument","Need at least two arguments to evaluate."},
    {"error_cmd_complexity_reached","The command exceeded the maximum calling complexity."},
    {"error_cmd_could_not_convert_to","Could not convert \"{0}\" to {1}."},
    {"error_cmd_no_matching_overload","No matching function overload could be found."},
    {"error_cmd_number_too_big","The number is too big."},
    {"error_config_multiple_keys_found","Found more than one matching key: {0}"},
    {"error_config_no_key_found","No config key matching the pattern found."},
    {"error_config_value_parse_error","The value could not be parsed."},
    {"error_could_not_create_bot","Could not create new instance."},
    {"error_feature_unavailable","This feature is currently unavailable."},
    {"error_history_could_not_create_entry","Entry could not be stored."},
    {"error_history_could_not_find_entry","Could not find entry with this id."},
    {"error_invalid_token_duration","Invalid token-valid duration."},
    {"error_invoker_not_visible","Invoker casted Ghost Walk."},
    {"error_io_in_use","The file still in use."},
    {"error_io_missing_permission","The bot does not have the required system permission."},
    {"error_io_unknown_error","An unknown error occoured."},
    {"error_media_failed_to_parse_id","The id could not get parsed."},
    {"error_media_file_not_found","The resource could not be found."},
    {"error_media_image_not_found","No image could not be found."},
    {"error_media_internal_invalid","Invalid or malformed response parts."},
    {"error_media_internal_missing","Empty or missing response parts."},
    {"error_media_invalid_image","The image is invalid."},
    {"error_media_invalid_uri","Invalid uri."},
    {"error_media_no_stream_extracted","No stream extracted."},
    {"error_missing_right","You cannot execute '{0}'. You are missing the '{1}' right!"},
    {"error_missing_session_context","Missing session context."},
    {"error_net_empty_response","Request got empty response."},
    {"error_net_error_status_code","Got error status code."},
    {"error_net_no_connection","No connection could be established."},
    {"error_net_timeout","Request timed out."},
    {"error_net_unknown","Unknown request error."},
    {"error_no_active_token","No active token found."},
    {"error_no_help","No help found."},
    {"error_no_invoker_in_context","No invoker in context."},
    {"error_no_session_in_context","Missing session context."},
    {"error_no_target_channel","No target channel found."},
    {"error_no_teamspeak_in_context","No teamspeak connection in context."},
    {"error_no_uid_found","No Uid found to register token for."},
    {"error_not_available_from_api","This command is not available as API."},
    {"error_not_found","Not found."},
    {"error_nothing_to_return","Can't find a fitting return type to return."},
    {"error_playlist_broken_file","The playlist file is corrupted. Only admins can modify it until fixed."},
    {"error_playlist_cannot_access_not_owned","You cannot access a playlist which you dont own."},
    {"error_playlist_is_empty","Nothing to play..."},
    {"error_playlist_item_index_out_of_range","Index must be within playlist length."},
    {"error_playlist_name_invalid_character","The name contains invalid characters; please only use [a-zA-Z0-9_-]."},
    {"error_playlist_name_invalid_empty","An empty name is not valid."},
    {"error_playlist_name_invalid_too_long","The name length must be <64."},
    {"error_playlist_no_store_directory","No playlist directory has been set up."},
    {"error_playlist_not_found","The playlist could not be found."},
    {"error_playlist_special_not_found","Special list not found."},
    {"error_playmgr_internal_error","Internal error."},
    {"error_playmgr_many_songs_failed","A few songs failed to start, use {0} to continue."},
    {"error_plugin_error","Plugin error: {0}"},
    {"error_resfac_could_not_load","Could not load."},
    {"error_resfac_multiple_factories_failed","Considered multiple factories but all failed."},
    {"error_resfac_no_registered_factory","No registered factory for \"{0}\" found."},
    {"error_select_empty","Nothing to select..."},
    {"error_ts_cannot_move","Cannot move there."},
    {"error_ts_cannot_set_commander","Cannot set commander mode."},
    {"error_ts_code_2568","Missing teamspeak permissions."},
    {"error_ts_code_781","Invalid channel password."},
    {"error_ts_error","Teamspeak Error: {0}"},
    {"error_ts_file_too_big","The file to upload is too big."},
    {"error_ts_invalid_name","The new name is too long or invalid."},
    {"error_ts_msg_too_long","The message to send is longer than the allowed maximum."},
    {"error_ts_no_client_found","No client found."},
    {"error_ts_unknown_error","Unknown Teamspeak Error."},
    {"error_unrecognized_descriptor","Unrecognized descriptor."},
    {"error_use_private","Please use this command in a private session."},
    {"error_value_not_in_range","Your value is out of range. Select one between {0} and {1}."},
    {"error_ytdl_empty_response","No youtube-dl response"},
    {"error_ytdl_failed_to_run","Failed to run youtube-dl."},
    {"error_ytdl_not_found","Youtube-Dl could not be found. The song/video cannot be played due to restrictions."},
    {"error_ytdl_song_failed_to_load","youtube-dl failed to load the resource."},
    {"info_bot_might_be_unresponsive","This might take a while and make the bot unresponsive in meanwhile."},
    {"info_botstatus_quiztime","<Quiztime!>"},
    {"info_botstatus_sleeping","<Sleeping>"},
    {"info_cleanup_done","Cleanup done!"},
    {"info_currently_not_playing","There is nothing on right now..."},
    {"info_currently_playing","Now playing: {0}"},
    {"info_empty","<empty>"},
    {"info_number","number"},
    {"info_off","off"},
    {"info_ok","Ok"},
    {"info_on","on"},
    {"info_playmgr_no_next_song","No next song could be played."},
    {"info_playmgr_no_previous_song","No previous song could be played."},
    {"info_quizmode_is_active","Sorry, you have to guess!"},
    {"info_removed","Removed \"{0}\""},
    {"info_status_channelcommander","Channel commander is {0}"},
    {"info_status_quizmode","Quizmode is {0}"},
    {"info_status_random","Random is {0}"},
}};
inline std::optional<std::string_view> builtin(std::string_view key) noexcept {
    auto it=std::lower_bound(defaults.begin(),defaults.end(),key,[](const auto& pair,auto k){return pair.first<k;});
    if(it==defaults.end()||it->first!=key)return {};
    return it->second;
}
inline std::optional<std::string> normalize(std::string_view culture){
    if(culture.size()>64)return {};
    std::string result;bool previous_dash=true;
    for(char c:culture){
        if(c=='-'){if(previous_dash)return {};previous_dash=true;}
        else if((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')){
            if(c>='A'&&c<='Z')c=static_cast<char>(c+('a'-'A'));previous_dash=false;
        }else return {};
        result.push_back(c);
    }
    if(!result.empty()&&previous_dash)return {};
    return result;
}
}
// Owner-serialized catalog. No thread-local culture and no managed assembly loading.
class NativeLocalizationCatalog {
public:
    using ResourceSet=std::map<std::string,std::string,std::less<>>;
    static constexpr std::size_t max_cultures=64,max_entries=4096,max_pack_bytes=2*1024*1024;
    [[nodiscard]] bool set_resource_set(std::string_view culture,ResourceSet set){
        auto name=native_localization_detail::normalize(culture);
        if(!name||name->empty()||set.size()>max_entries||
            (!sets_.contains(*name)&&sets_.size()>=max_cultures))return false;
        std::size_t bytes=0;
        for(const auto& [key,value]:set){
            if(key.empty()||key.size()>256||value.size()>65536||
               !native_utf8_to_utf16(key)||!native_utf8_to_utf16(value))return false;
            if(key.size()+value.size()>max_pack_bytes-bytes)return false;
            bytes+=key.size()+value.size();
        }
        sets_.insert_or_assign(std::move(*name),std::move(set));return true;
    }
    // Parse data-only language packs; failed replacement leaves the old pack intact.
    [[nodiscard]] bool load_json(std::string_view culture,std::string_view json){
        auto root=NativeJsonParser::parse(json,{max_pack_bytes,max_entries+1,4,65536});
        if(!root)return false;
        auto obj=std::get_if<NativeJson::Object>(&root->value);
        if(!obj||obj->size()>max_entries)return false;
        ResourceSet set;
        for(auto& [key,node]:*obj){
            auto value=std::get_if<std::string>(&node.value);if(!value)return false;
            set.emplace(key,std::move(*value));
        }
        return set_resource_set(culture,std::move(set));
    }
    [[nodiscard]] const ResourceSet* exact(std::string_view culture)const{
        auto name=native_localization_detail::normalize(culture);if(!name)return nullptr;
        auto it=sets_.find(*name);return it==sets_.end()?nullptr:&it->second;
    }
    [[nodiscard]] bool available(std::string_view culture)const{
        auto name=native_localization_detail::normalize(culture);if(!name)return false;
        for(;;){
            if(name->empty()||*name=="en"||sets_.contains(*name))return true;
            auto dash=name->rfind('-');if(dash==name->npos)return false;name->resize(dash);
        }
    }
    [[nodiscard]] std::optional<std::string> get(std::string_view key,std::string_view culture={})const{
        auto name=native_localization_detail::normalize(culture);
        if(name)while(!name->empty()){
            auto it=sets_.find(*name);
            if(it!=sets_.end())if(auto value=it->second.find(key);value!=it->second.end())return value->second;
            auto dash=name->rfind('-');if(dash==name->npos)break;name->resize(dash);
        }
        auto fallback=native_localization_detail::builtin(key);
        if(fallback)return std::string(*fallback);return {};
    }
private:
    std::map<std::string,ResourceSet,std::less<>> sets_;
};
// Per-bot selection. Catalog lifetime is owned by the application;
// loading and publishing pack files remains an explicit owner operation.
class NativeLocalizationSelection {
    std::string culture_;bool loaded_=false;
public:
    [[nodiscard]] bool select(const NativeLocalizationCatalog& catalog,std::string_view culture){
        auto name=native_localization_detail::normalize(culture);
        if(!name||!catalog.available(*name)){culture_.clear();loaded_=false;return false;}
        culture_=std::move(*name);loaded_=true;return true;
    }
    [[nodiscard]] bool loaded()const noexcept{return loaded_;}
    [[nodiscard]] std::string_view culture()const noexcept{return culture_;}
    [[nodiscard]] std::optional<std::string> get(const NativeLocalizationCatalog& catalog,std::string_view key)const{
        return catalog.get(key,culture_);
    }
};
// Generated from strings.Designer.cs and strings.resx at R74.
namespace native_strings {
inline std::optional<std::string> _undocumented(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("_undocumented",culture);}
inline std::optional<std::string> cmd_add_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_add_help",culture);}
inline std::optional<std::string> cmd_alias_add_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_alias_add_help",culture);}
inline std::optional<std::string> cmd_alias_list_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_alias_list_help",culture);}
inline std::optional<std::string> cmd_alias_remove_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_alias_remove_help",culture);}
inline std::optional<std::string> cmd_alias_show_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_alias_show_help",culture);}
inline std::optional<std::string> cmd_api_token_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_api_token_help",culture);}
inline std::optional<std::string> cmd_bot_avatar_clear_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_avatar_clear_help",culture);}
inline std::optional<std::string> cmd_bot_avatar_set_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_avatar_set_help",culture);}
inline std::optional<std::string> cmd_bot_badges_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_badges_help",culture);}
inline std::optional<std::string> cmd_bot_come_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_come_help",culture);}
inline std::optional<std::string> cmd_bot_commander_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_commander_help",culture);}
inline std::optional<std::string> cmd_bot_commander_off_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_commander_off_help",culture);}
inline std::optional<std::string> cmd_bot_commander_on_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_commander_on_help",culture);}
inline std::optional<std::string> cmd_bot_connect_template_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_connect_template_help",culture);}
inline std::optional<std::string> cmd_bot_connect_to_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_connect_to_help",culture);}
inline std::optional<std::string> cmd_bot_description_set_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_description_set_help",culture);}
inline std::optional<std::string> cmd_bot_disconnect_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_disconnect_help",culture);}
inline std::optional<std::string> cmd_bot_info_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_info_help",culture);}
inline std::optional<std::string> cmd_bot_info_id_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_info_id_help",culture);}
inline std::optional<std::string> cmd_bot_list_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_list_help",culture);}
inline std::optional<std::string> cmd_bot_move_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_move_help",culture);}
inline std::optional<std::string> cmd_bot_name_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_name_help",culture);}
inline std::optional<std::string> cmd_bot_save_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_save_help",culture);}
inline std::optional<std::string> cmd_bot_setup_error(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_setup_error",culture);}
inline std::optional<std::string> cmd_bot_setup_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_setup_help",culture);}
inline std::optional<std::string> cmd_bot_use_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_bot_use_help",culture);}
inline std::optional<std::string> cmd_clear_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_clear_help",culture);}
inline std::optional<std::string> cmd_eval_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_eval_help",culture);}
inline std::optional<std::string> cmd_getmy_all_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getmy_all_help",culture);}
inline std::optional<std::string> cmd_getmy_channel_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getmy_channel_help",culture);}
inline std::optional<std::string> cmd_getmy_dbid_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getmy_dbid_help",culture);}
inline std::optional<std::string> cmd_getmy_id_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getmy_id_help",culture);}
inline std::optional<std::string> cmd_getmy_name_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getmy_name_help",culture);}
inline std::optional<std::string> cmd_getmy_uid_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getmy_uid_help",culture);}
inline std::optional<std::string> cmd_getuser_all_byid_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getuser_all_byid_help",culture);}
inline std::optional<std::string> cmd_getuser_all_byname_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getuser_all_byname_help",culture);}
inline std::optional<std::string> cmd_getuser_channel_byid_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getuser_channel_byid_help",culture);}
inline std::optional<std::string> cmd_getuser_dbid_byid_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getuser_dbid_byid_help",culture);}
inline std::optional<std::string> cmd_getuser_id_byname_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getuser_id_byname_help",culture);}
inline std::optional<std::string> cmd_getuser_name_bydbid_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getuser_name_bydbid_help",culture);}
inline std::optional<std::string> cmd_getuser_name_byid_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getuser_name_byid_help",culture);}
inline std::optional<std::string> cmd_getuser_uid_bydbid_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getuser_uid_bydbid_help",culture);}
inline std::optional<std::string> cmd_getuser_uid_byid_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_getuser_uid_byid_help",culture);}
inline std::optional<std::string> cmd_help_error_ambiguous_command(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_help_error_ambiguous_command",culture);}
inline std::optional<std::string> cmd_help_error_no_further_subfunctions(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_help_error_no_further_subfunctions",culture);}
inline std::optional<std::string> cmd_help_error_no_matching_command(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_help_error_no_matching_command",culture);}
inline std::optional<std::string> cmd_help_error_unknown_error(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_help_error_unknown_error",culture);}
inline std::optional<std::string> cmd_help_header(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_help_header",culture);}
inline std::optional<std::string> cmd_help_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_help_help",culture);}
inline std::optional<std::string> cmd_help_info_contains_subfunctions(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_help_info_contains_subfunctions",culture);}
inline std::optional<std::string> cmd_history_add_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_add_help",culture);}
inline std::optional<std::string> cmd_history_clean_confirm_clean(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_clean_confirm_clean",culture);}
inline std::optional<std::string> cmd_history_clean_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_clean_help",culture);}
inline std::optional<std::string> cmd_history_clean_removedefective_confirm_clean(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_clean_removedefective_confirm_clean",culture);}
inline std::optional<std::string> cmd_history_clean_removedefective_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_clean_removedefective_help",culture);}
inline std::optional<std::string> cmd_history_delete_confirm(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_delete_confirm",culture);}
inline std::optional<std::string> cmd_history_delete_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_delete_help",culture);}
inline std::optional<std::string> cmd_history_from_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_from_help",culture);}
inline std::optional<std::string> cmd_history_id_last(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_id_last",culture);}
inline std::optional<std::string> cmd_history_id_next(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_id_next",culture);}
inline std::optional<std::string> cmd_history_id_string_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_id_string_help",culture);}
inline std::optional<std::string> cmd_history_id_uint_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_id_uint_help",culture);}
inline std::optional<std::string> cmd_history_last_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_last_help",culture);}
inline std::optional<std::string> cmd_history_last_int_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_last_int_help",culture);}
inline std::optional<std::string> cmd_history_last_is_empty(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_last_is_empty",culture);}
inline std::optional<std::string> cmd_history_play_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_play_help",culture);}
inline std::optional<std::string> cmd_history_rename_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_rename_help",culture);}
inline std::optional<std::string> cmd_history_rename_invalid_name(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_rename_invalid_name",culture);}
inline std::optional<std::string> cmd_history_till_DateTime_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_till_DateTime_help",culture);}
inline std::optional<std::string> cmd_history_till_string_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_till_string_help",culture);}
inline std::optional<std::string> cmd_history_title_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_history_title_help",culture);}
inline std::optional<std::string> cmd_if_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_if_help",culture);}
inline std::optional<std::string> cmd_if_unknown_operator(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_if_unknown_operator",culture);}
inline std::optional<std::string> cmd_info_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_info_help",culture);}
inline std::optional<std::string> cmd_json_merge_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_json_merge_help",culture);}
inline std::optional<std::string> cmd_jump_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_jump_help",culture);}
inline std::optional<std::string> cmd_kickme_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_kickme_help",culture);}
inline std::optional<std::string> cmd_kickme_missing_permission(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_kickme_missing_permission",culture);}
inline std::optional<std::string> cmd_link_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_link_help",culture);}
inline std::optional<std::string> cmd_list_add_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_add_help",culture);}
inline std::optional<std::string> cmd_list_clear_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_clear_help",culture);}
inline std::optional<std::string> cmd_list_delete_cannot_delete_others_playlist(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_delete_cannot_delete_others_playlist",culture);}
inline std::optional<std::string> cmd_list_delete_confirm(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_delete_confirm",culture);}
inline std::optional<std::string> cmd_list_delete_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_delete_help",culture);}
inline std::optional<std::string> cmd_list_get_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_get_help",culture);}
inline std::optional<std::string> cmd_list_item_delete_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_item_delete_help",culture);}
inline std::optional<std::string> cmd_list_item_move_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_item_move_help",culture);}
inline std::optional<std::string> cmd_list_item_name_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_item_name_help",culture);}
inline std::optional<std::string> cmd_list_list_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_list_help",culture);}
inline std::optional<std::string> cmd_list_load_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_load_help",culture);}
inline std::optional<std::string> cmd_list_load_response(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_load_response",culture);}
inline std::optional<std::string> cmd_list_merge_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_merge_help",culture);}
inline std::optional<std::string> cmd_list_name_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_name_help",culture);}
inline std::optional<std::string> cmd_list_play_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_play_help",culture);}
inline std::optional<std::string> cmd_list_queue_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_queue_help",culture);}
inline std::optional<std::string> cmd_list_save_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_save_help",culture);}
inline std::optional<std::string> cmd_list_show_header(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_show_header",culture);}
inline std::optional<std::string> cmd_list_show_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_list_show_help",culture);}
inline std::optional<std::string> cmd_next_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_next_help",culture);}
inline std::optional<std::string> cmd_parse_command_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_parse_command_help",culture);}
inline std::optional<std::string> cmd_pause_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_pause_help",culture);}
inline std::optional<std::string> cmd_play_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_play_help",culture);}
inline std::optional<std::string> cmd_plugin_list_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_plugin_list_help",culture);}
inline std::optional<std::string> cmd_plugin_load_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_plugin_load_help",culture);}
inline std::optional<std::string> cmd_plugin_unload_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_plugin_unload_help",culture);}
inline std::optional<std::string> cmd_pm_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_pm_help",culture);}
inline std::optional<std::string> cmd_pm_hi(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_pm_hi",culture);}
inline std::optional<std::string> cmd_pm_user_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_pm_user_help",culture);}
inline std::optional<std::string> cmd_previous_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_previous_help",culture);}
inline std::optional<std::string> cmd_print_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_print_help",culture);}
inline std::optional<std::string> cmd_queue_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_queue_help",culture);}
inline std::optional<std::string> cmd_quit_confirm(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_quit_confirm",culture);}
inline std::optional<std::string> cmd_quit_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_quit_help",culture);}
inline std::optional<std::string> cmd_quiz_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_quiz_help",culture);}
inline std::optional<std::string> cmd_quiz_off_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_quiz_off_help",culture);}
inline std::optional<std::string> cmd_quiz_off_no_cheating(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_quiz_off_no_cheating",culture);}
inline std::optional<std::string> cmd_quiz_on_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_quiz_on_help",culture);}
inline std::optional<std::string> cmd_random_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_random_help",culture);}
inline std::optional<std::string> cmd_random_off_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_random_off_help",culture);}
inline std::optional<std::string> cmd_random_on_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_random_on_help",culture);}
inline std::optional<std::string> cmd_random_seed_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_random_seed_help",culture);}
inline std::optional<std::string> cmd_random_seed_int_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_random_seed_int_help",culture);}
inline std::optional<std::string> cmd_random_seed_only_letters_allowed(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_random_seed_only_letters_allowed",culture);}
inline std::optional<std::string> cmd_random_seed_string_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_random_seed_string_help",culture);}
inline std::optional<std::string> cmd_repeat_all_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_repeat_all_help",culture);}
inline std::optional<std::string> cmd_repeat_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_repeat_help",culture);}
inline std::optional<std::string> cmd_repeat_info_all(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_repeat_info_all",culture);}
inline std::optional<std::string> cmd_repeat_info_off(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_repeat_info_off",culture);}
inline std::optional<std::string> cmd_repeat_info_one(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_repeat_info_one",culture);}
inline std::optional<std::string> cmd_repeat_off_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_repeat_off_help",culture);}
inline std::optional<std::string> cmd_repeat_one_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_repeat_one_help",culture);}
inline std::optional<std::string> cmd_rights_can_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_rights_can_help",culture);}
inline std::optional<std::string> cmd_rights_reload_error_parsing_file(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_rights_reload_error_parsing_file",culture);}
inline std::optional<std::string> cmd_rights_reload_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_rights_reload_help",culture);}
inline std::optional<std::string> cmd_rng_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_rng_help",culture);}
inline std::optional<std::string> cmd_rng_value_must_be_positive(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_rng_value_must_be_positive",culture);}
inline std::optional<std::string> cmd_search_header(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_search_header",culture);}
inline std::optional<std::string> cmd_search_no_result(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_search_no_result",culture);}
inline std::optional<std::string> cmd_seek_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_seek_help",culture);}
inline std::optional<std::string> cmd_seek_invalid_format(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_seek_invalid_format",culture);}
inline std::optional<std::string> cmd_seek_out_of_range(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_seek_out_of_range",culture);}
inline std::optional<std::string> cmd_select_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_select_help",culture);}
inline std::optional<std::string> cmd_settings_bot_reload_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_settings_bot_reload_help",culture);}
inline std::optional<std::string> cmd_settings_copy_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_settings_copy_help",culture);}
inline std::optional<std::string> cmd_settings_create_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_settings_create_help",culture);}
inline std::optional<std::string> cmd_settings_delete_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_settings_delete_help",culture);}
inline std::optional<std::string> cmd_settings_empty_usage(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_settings_empty_usage",culture);}
inline std::optional<std::string> cmd_settings_get_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_settings_get_help",culture);}
inline std::optional<std::string> cmd_settings_global_get_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_settings_global_get_help",culture);}
inline std::optional<std::string> cmd_settings_global_set_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_settings_global_set_help",culture);}
inline std::optional<std::string> cmd_settings_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_settings_help",culture);}
inline std::optional<std::string> cmd_settings_help_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_settings_help_help",culture);}
inline std::optional<std::string> cmd_settings_reload_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_settings_reload_help",culture);}
inline std::optional<std::string> cmd_settings_set_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_settings_set_help",culture);}
inline std::optional<std::string> cmd_song_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_song_help",culture);}
inline std::optional<std::string> cmd_song_position_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_song_position_help",culture);}
inline std::optional<std::string> cmd_stop_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_stop_help",culture);}
inline std::optional<std::string> cmd_subscribe_channel_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_subscribe_channel_help",culture);}
inline std::optional<std::string> cmd_subscribe_client_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_subscribe_client_help",culture);}
inline std::optional<std::string> cmd_subscribe_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_subscribe_help",culture);}
inline std::optional<std::string> cmd_subscribe_tempchannel_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_subscribe_tempchannel_help",culture);}
inline std::optional<std::string> cmd_take_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_take_help",culture);}
inline std::optional<std::string> cmd_take_not_enough_arguements(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_take_not_enough_arguements",culture);}
inline std::optional<std::string> cmd_unsubscribe_channel_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_unsubscribe_channel_help",culture);}
inline std::optional<std::string> cmd_unsubscribe_client_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_unsubscribe_client_help",culture);}
inline std::optional<std::string> cmd_unsubscribe_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_unsubscribe_help",culture);}
inline std::optional<std::string> cmd_unsubscribe_temporary_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_unsubscribe_temporary_help",culture);}
inline std::optional<std::string> cmd_version_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_version_help",culture);}
inline std::optional<std::string> cmd_volume_current(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_volume_current",culture);}
inline std::optional<std::string> cmd_volume_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_volume_help",culture);}
inline std::optional<std::string> cmd_volume_high_volume_confirm(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_volume_high_volume_confirm",culture);}
inline std::optional<std::string> cmd_volume_is_limited(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_volume_is_limited",culture);}
inline std::optional<std::string> cmd_volume_missing_high_volume_permission(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_volume_missing_high_volume_permission",culture);}
inline std::optional<std::string> cmd_volume_parse_error(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_volume_parse_error",culture);}
inline std::optional<std::string> cmd_whisper_all_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_whisper_all_help",culture);}
inline std::optional<std::string> cmd_whisper_group_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_whisper_group_help",culture);}
inline std::optional<std::string> cmd_whisper_group_missing_target(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_whisper_group_missing_target",culture);}
inline std::optional<std::string> cmd_whisper_group_superfluous_target(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_whisper_group_superfluous_target",culture);}
inline std::optional<std::string> cmd_whisper_list_header(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_whisper_list_header",culture);}
inline std::optional<std::string> cmd_whisper_list_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_whisper_list_help",culture);}
inline std::optional<std::string> cmd_whisper_list_target_none(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_whisper_list_target_none",culture);}
inline std::optional<std::string> cmd_whisper_list_target_voice(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_whisper_list_target_voice",culture);}
inline std::optional<std::string> cmd_whisper_list_target_whisper_channel(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_whisper_list_target_whisper_channel",culture);}
inline std::optional<std::string> cmd_whisper_list_target_whisper_clients(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_whisper_list_target_whisper_clients",culture);}
inline std::optional<std::string> cmd_whisper_list_target_whispergroup(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_whisper_list_target_whispergroup",culture);}
inline std::optional<std::string> cmd_whisper_off_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_whisper_off_help",culture);}
inline std::optional<std::string> cmd_whisper_subscription_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_whisper_subscription_help",culture);}
inline std::optional<std::string> cmd_xecute_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_xecute_help",culture);}
inline std::optional<std::string> cmd_yt_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("cmd_yt_help",culture);}
inline std::optional<std::string> error_bot_does_not_exist(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_bot_does_not_exist",culture);}
inline std::optional<std::string> error_call_error(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_call_error",culture);}
inline std::optional<std::string> error_call_unexpected_error(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_call_unexpected_error",culture);}
inline std::optional<std::string> error_cmd_at_least_four_argument(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_cmd_at_least_four_argument",culture);}
inline std::optional<std::string> error_cmd_at_least_n_arguments(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_cmd_at_least_n_arguments",culture);}
inline std::optional<std::string> error_cmd_at_least_one_argument(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_cmd_at_least_one_argument",culture);}
inline std::optional<std::string> error_cmd_at_least_three_argument(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_cmd_at_least_three_argument",culture);}
inline std::optional<std::string> error_cmd_at_least_two_argument(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_cmd_at_least_two_argument",culture);}
inline std::optional<std::string> error_cmd_complexity_reached(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_cmd_complexity_reached",culture);}
inline std::optional<std::string> error_cmd_could_not_convert_to(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_cmd_could_not_convert_to",culture);}
inline std::optional<std::string> error_cmd_no_matching_overload(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_cmd_no_matching_overload",culture);}
inline std::optional<std::string> error_cmd_number_too_big(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_cmd_number_too_big",culture);}
inline std::optional<std::string> error_config_multiple_keys_found(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_config_multiple_keys_found",culture);}
inline std::optional<std::string> error_config_no_key_found(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_config_no_key_found",culture);}
inline std::optional<std::string> error_config_value_parse_error(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_config_value_parse_error",culture);}
inline std::optional<std::string> error_could_not_create_bot(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_could_not_create_bot",culture);}
inline std::optional<std::string> error_feature_unavailable(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_feature_unavailable",culture);}
inline std::optional<std::string> error_history_could_not_create_entry(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_history_could_not_create_entry",culture);}
inline std::optional<std::string> error_history_could_not_find_entry(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_history_could_not_find_entry",culture);}
inline std::optional<std::string> error_invalid_token_duration(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_invalid_token_duration",culture);}
inline std::optional<std::string> error_invoker_not_visible(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_invoker_not_visible",culture);}
inline std::optional<std::string> error_io_in_use(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_io_in_use",culture);}
inline std::optional<std::string> error_io_missing_permission(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_io_missing_permission",culture);}
inline std::optional<std::string> error_io_unknown_error(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_io_unknown_error",culture);}
inline std::optional<std::string> error_media_failed_to_parse_id(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_media_failed_to_parse_id",culture);}
inline std::optional<std::string> error_media_file_not_found(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_media_file_not_found",culture);}
inline std::optional<std::string> error_media_image_not_found(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_media_image_not_found",culture);}
inline std::optional<std::string> error_media_internal_invalid(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_media_internal_invalid",culture);}
inline std::optional<std::string> error_media_internal_missing(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_media_internal_missing",culture);}
inline std::optional<std::string> error_media_invalid_image(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_media_invalid_image",culture);}
inline std::optional<std::string> error_media_invalid_uri(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_media_invalid_uri",culture);}
inline std::optional<std::string> error_media_no_stream_extracted(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_media_no_stream_extracted",culture);}
inline std::optional<std::string> error_missing_right(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_missing_right",culture);}
inline std::optional<std::string> error_missing_session_context(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_missing_session_context",culture);}
inline std::optional<std::string> error_net_empty_response(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_net_empty_response",culture);}
inline std::optional<std::string> error_net_error_status_code(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_net_error_status_code",culture);}
inline std::optional<std::string> error_net_no_connection(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_net_no_connection",culture);}
inline std::optional<std::string> error_net_timeout(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_net_timeout",culture);}
inline std::optional<std::string> error_net_unknown(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_net_unknown",culture);}
inline std::optional<std::string> error_no_active_token(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_no_active_token",culture);}
inline std::optional<std::string> error_no_help(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_no_help",culture);}
inline std::optional<std::string> error_no_invoker_in_context(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_no_invoker_in_context",culture);}
inline std::optional<std::string> error_no_session_in_context(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_no_session_in_context",culture);}
inline std::optional<std::string> error_no_target_channel(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_no_target_channel",culture);}
inline std::optional<std::string> error_no_teamspeak_in_context(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_no_teamspeak_in_context",culture);}
inline std::optional<std::string> error_no_uid_found(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_no_uid_found",culture);}
inline std::optional<std::string> error_not_available_from_api(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_not_available_from_api",culture);}
inline std::optional<std::string> error_not_found(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_not_found",culture);}
inline std::optional<std::string> error_nothing_to_return(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_nothing_to_return",culture);}
inline std::optional<std::string> error_playlist_broken_file(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_playlist_broken_file",culture);}
inline std::optional<std::string> error_playlist_cannot_access_not_owned(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_playlist_cannot_access_not_owned",culture);}
inline std::optional<std::string> error_playlist_is_empty(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_playlist_is_empty",culture);}
inline std::optional<std::string> error_playlist_item_index_out_of_range(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_playlist_item_index_out_of_range",culture);}
inline std::optional<std::string> error_playlist_name_invalid_character(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_playlist_name_invalid_character",culture);}
inline std::optional<std::string> error_playlist_name_invalid_empty(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_playlist_name_invalid_empty",culture);}
inline std::optional<std::string> error_playlist_name_invalid_too_long(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_playlist_name_invalid_too_long",culture);}
inline std::optional<std::string> error_playlist_no_store_directory(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_playlist_no_store_directory",culture);}
inline std::optional<std::string> error_playlist_not_found(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_playlist_not_found",culture);}
inline std::optional<std::string> error_playlist_special_not_found(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_playlist_special_not_found",culture);}
inline std::optional<std::string> error_playmgr_internal_error(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_playmgr_internal_error",culture);}
inline std::optional<std::string> error_playmgr_many_songs_failed(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_playmgr_many_songs_failed",culture);}
inline std::optional<std::string> error_plugin_error(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_plugin_error",culture);}
inline std::optional<std::string> error_resfac_could_not_load(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_resfac_could_not_load",culture);}
inline std::optional<std::string> error_resfac_multiple_factories_failed(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_resfac_multiple_factories_failed",culture);}
inline std::optional<std::string> error_resfac_no_registered_factory(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_resfac_no_registered_factory",culture);}
inline std::optional<std::string> error_select_empty(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_select_empty",culture);}
inline std::optional<std::string> error_ts_cannot_move(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_ts_cannot_move",culture);}
inline std::optional<std::string> error_ts_cannot_set_commander(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_ts_cannot_set_commander",culture);}
inline std::optional<std::string> error_ts_code_2568(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_ts_code_2568",culture);}
inline std::optional<std::string> error_ts_code_781(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_ts_code_781",culture);}
inline std::optional<std::string> error_ts_error(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_ts_error",culture);}
inline std::optional<std::string> error_ts_file_too_big(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_ts_file_too_big",culture);}
inline std::optional<std::string> error_ts_invalid_name(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_ts_invalid_name",culture);}
inline std::optional<std::string> error_ts_msg_too_long(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_ts_msg_too_long",culture);}
inline std::optional<std::string> error_ts_no_client_found(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_ts_no_client_found",culture);}
inline std::optional<std::string> error_ts_unknown_error(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_ts_unknown_error",culture);}
inline std::optional<std::string> error_unrecognized_descriptor(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_unrecognized_descriptor",culture);}
inline std::optional<std::string> error_use_private(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_use_private",culture);}
inline std::optional<std::string> error_value_not_in_range(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_value_not_in_range",culture);}
inline std::optional<std::string> error_ytdl_empty_response(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_ytdl_empty_response",culture);}
inline std::optional<std::string> error_ytdl_failed_to_run(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_ytdl_failed_to_run",culture);}
inline std::optional<std::string> error_ytdl_not_found(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_ytdl_not_found",culture);}
inline std::optional<std::string> error_ytdl_song_failed_to_load(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("error_ytdl_song_failed_to_load",culture);}
inline std::optional<std::string> info_bot_might_be_unresponsive(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_bot_might_be_unresponsive",culture);}
inline std::optional<std::string> info_botstatus_quiztime(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_botstatus_quiztime",culture);}
inline std::optional<std::string> info_botstatus_sleeping(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_botstatus_sleeping",culture);}
inline std::optional<std::string> info_cleanup_done(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_cleanup_done",culture);}
inline std::optional<std::string> info_currently_not_playing(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_currently_not_playing",culture);}
inline std::optional<std::string> info_currently_playing(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_currently_playing",culture);}
inline std::optional<std::string> info_empty(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_empty",culture);}
inline std::optional<std::string> info_number(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_number",culture);}
inline std::optional<std::string> info_off(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_off",culture);}
inline std::optional<std::string> info_ok(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_ok",culture);}
inline std::optional<std::string> info_on(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_on",culture);}
inline std::optional<std::string> info_playmgr_no_next_song(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_playmgr_no_next_song",culture);}
inline std::optional<std::string> info_playmgr_no_previous_song(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_playmgr_no_previous_song",culture);}
inline std::optional<std::string> info_quizmode_is_active(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_quizmode_is_active",culture);}
inline std::optional<std::string> info_removed(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_removed",culture);}
inline std::optional<std::string> info_status_channelcommander(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_status_channelcommander",culture);}
inline std::optional<std::string> info_status_quizmode(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_status_quizmode",culture);}
inline std::optional<std::string> info_status_random(const NativeLocalizationCatalog& catalog,std::string_view culture={}){return catalog.get("info_status_random",culture);}
}
} // namespace mssv
