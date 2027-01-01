using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

namespace KeyKeyPreferences
{
    public sealed partial class PreferencesForm
    {
        // Programmatic UI hooks used by `--self-test` to verify Module Management & Generic tab end-to-end.
        public bool SetModuleEnabledForTest(string moduleId, bool enabled)
        {
            for (int i = 0; i < _moduleListIds.Count; ++i)
            {
                if (string.Equals(_moduleListIds[i], moduleId, StringComparison.Ordinal))
                {
                    _chkModules.SetItemChecked(i, enabled);
                    return _chkModules.GetItemChecked(i) == enabled;
                }
            }
            return false;
        }

        public bool IsModuleEnabledForTest(string moduleId)
        {
            for (int i = 0; i < _moduleListIds.Count; ++i)
            {
                if (string.Equals(_moduleListIds[i], moduleId, StringComparison.Ordinal))
                {
                    return _chkModules.GetItemChecked(i);
                }
            }
            return false;
        }

        public bool InstallCinAndRefreshForTest(string sourcePath)
        {
            CinTableInfo installed;
            string err;
            if (!CinHelper.InstallCinHeadless(_userDir, sourcePath, out installed, out err) || installed == null)
            {
                return false;
            }
            RefreshAfterCinInventoryChanged(installed.ModuleId, new[] { installed.ModuleId });
            return true;
        }

        public void SetCtrlBackslashToggleForTest(bool enabled)
        {
            _chkCtrlBackslash.Checked = enabled;
        }

        public bool SelectGenericModuleForTest(string moduleId)
        {
            for (int i = 0; i < _lstGenericModules.Items.Count; ++i)
            {
                var item = _lstGenericModules.Items[i] as ModuleListItem;
                if (item != null && string.Equals(item.Id, moduleId, StringComparison.Ordinal))
                {
                    _lstGenericModules.SelectedIndex = i;
                    return true;
                }
            }
            return false;
        }

        public void SetSelectedGenericOptionsForTest(
            int maxLen,
            bool commitAtMax,
            bool dynamicFreq,
            bool clearOnError,
            bool autoCompose,
            bool spaceFirst,
            string matchOne,
            string matchZeroOrMore)
        {
            _numGenMaxLen.Value = Math.Max(_numGenMaxLen.Minimum, Math.Min(_numGenMaxLen.Maximum, maxLen));
            _chkGenCommitAtMax.Checked = commitAtMax;
            _chkGenDynamicFreq.Checked = dynamicFreq;
            _chkGenClearOnError.Checked = clearOnError;
            _chkGenAutoCompose.Checked = autoCompose;
            _chkGenSpaceFirst.Checked = spaceFirst;
            _txtGenMatchOne.Text = matchOne ?? string.Empty;
            _txtGenMatchMore.Text = matchZeroOrMore ?? string.Empty;
            CommitActiveGenericControlsToDoc();
        }

        public void SetStroke5NumpadModeForTest(bool enabled)
        {
            if (_chkGenStroke5Numpad == null) return;
            _chkGenStroke5Numpad.Checked = enabled;
            CommitActiveGenericControlsToDoc();
        }

        public bool IsStroke5NumpadGroupVisibleForTest()
        {
            if (_grpGenStroke5Numpad == null) return false;
            return Visible ? _grpGenStroke5Numpad.Visible : (_stroke5NumpadVisible && _grpGenStroke5Numpad.Enabled);
        }

        public void SetShiftUppercaseForTest(bool enabled)
        {
            _chkShiftUppercase.Checked = enabled;
        }

        public void SetOneKeyTriggerForTest(string trigger)
        {
            SelectComboByKey(_cmbOneKeyTrigger, trigger ?? string.Empty);
        }

        public void SetRepeatCommitKeyForTest(string key)
        {
            SelectComboByKey(_cmbRepeatCommitKey, key ?? string.Empty);
        }

        public void SetChineseConverterToggleKeyForTest(string key)
        {
            SelectComboByKey(_cmbSimpToggleKey, string.IsNullOrEmpty(key) ? string.Empty : key.Trim().ToLowerInvariant());
        }

        public void SetUiLanguageForTest(string lang)
        {
            SelectComboByKey(_cmbUiLang, NormalizeUiLanguage(lang));
        }

        public int GetActivePageIndexForTest()
        {
            return _pages.IndexOf(_activePage);
        }

        public int SetPhraseFilterForTest(string filter)
        {
            if (_txtPhraseFilter == null) return -1;
            _txtPhraseFilter.Text = filter ?? string.Empty;
            RefreshPhraseGrid();
            return _phraseGrid != null ? _phraseGrid.Rows.Count : 0;
        }

        public bool TestAutoPhraseReadingAndAddForTest()
        {
            if (_txtNewPhrase == null || _txtNewReading == null || _phraseGrid == null) return false;
            SelectPage(_tabPhrases);
            SelectComboByKey(_cmbPhraseReadingMode, "Cantonese");
            _txtNewPhrase.Text = "\u5514\u8A72"; // 唔該
            string autoReading = (_txtNewReading.Text ?? string.Empty).Trim();
            if (File.Exists(_systemDbPath))
            {
                if (string.IsNullOrEmpty(autoReading) || autoReading.Contains("\u7CB5:"))
                {
                    return false;
                }
            }
            else
            {
                _txtNewReading.Text = "m goi";
            }
            AddUserPhrase();
            if (_phraseGrid.Rows.Count < 1) return false;
            if (_phraseGrid.RowTemplate != null && _phraseGrid.Rows[0].Height != _phraseGrid.RowTemplate.Height) return false;
            int filteredMatch = SetPhraseFilterForTest("\u5514\u8A72");
            int filteredMiss = SetPhraseFilterForTest("no_such_phrase_xyz");
            SetPhraseFilterForTest(string.Empty);
            bool storedAsCantonese = false;
            for (int r = 0; r < _phraseGrid.Rows.Count; ++r)
            {
                if (string.Equals(Convert.ToString(_phraseGrid.Rows[r].Cells[0].Value), "\u5514\u8A72", StringComparison.Ordinal))
                {
                    var key = _phraseGrid.Rows[r].Tag as PhraseRowKey;
                    storedAsCantonese = (key != null && !string.IsNullOrEmpty(key.Reading) && key.Reading.StartsWith("\u7CB5:", StringComparison.Ordinal));
                    _phraseGrid.ClearSelection();
                    _phraseGrid.Rows[r].Selected = true;
                    DeleteSelectedPhrase();
                    break;
                }
            }
            return storedAsCantonese && filteredMatch == 1 && filteredMiss == 0;
        }

        public bool TestInlineEnterSafetyForTest()
        {
            if (!HandleInlineEnterOnControl(_txtPhraseFilter)) return false;
            _txtNewSnippetCategory.Text = "EnterSafeCat";
            if (!HandleInlineEnterOnControl(_txtNewSnippetCategory)) return false;
            _txtNewSnippetItem.Text = "EnterSafeItem";
            if (!HandleInlineEnterOnControl(_txtNewSnippetItem)) return false;
            RemoveSelectedSnippetCategory();
            ClearDirty();
            _userCannedDirty = false;
            return true;
        }

        public void SetPlayErrorSoundForTest(bool enabled)
        {
            _chkPlayErrorSound.Checked = enabled;
        }

        public void SetShowFloatingBarForTest(bool enabled)
        {
            _chkShowFloatingBar.Checked = enabled;
        }

        public bool TestCoreKeyKeyParityUiForTest()
        {
            // 1. Shift / Caps Lock mutual exclusion + Issue #41 non-destructive InitialInputMode lock & hint
            bool origShift = _chkShiftToggle.Checked;
            bool origCaps = _chkCapsLockAlpha.Checked;
            string origInitMode = SelectedComboKey(_cmbInitialMode, "Chinese");
            SelectComboByKey(_cmbInitialMode, "English");
            _chkCapsLockAlpha.Checked = true;
            if (_chkShiftToggle.Checked) return false;
            if (_cmbInitialMode.Enabled || !IsInitialModeCapsHintVisibleForTest()) return false;
            if (SelectedComboKey(_cmbInitialMode, "Chinese") != "English") return false;
            _chkShiftToggle.Checked = true;
            if (_chkCapsLockAlpha.Checked) return false;
            if (!_cmbInitialMode.Enabled || IsInitialModeCapsHintVisibleForTest()) return false;
            if (SelectedComboKey(_cmbInitialMode, "Chinese") != "English") return false;
            SelectComboByKey(_cmbInitialMode, origInitMode);
            _chkShiftToggle.Checked = origShift;
            _chkCapsLockAlpha.Checked = origCaps;
            RefreshInitialModeControlState();

            // 2. Cangjie & Quick independent Gen 3 vs Gen 5 editing (zero blind cross-generation overwrite)
            SelectPage(_tabCangjieSimplex);
            string origCjGen = SelectedComboKey(_cmbCjGeneration, "3");
            SelectComboByKey(_cmbCjGeneration, "5");
            string origPunct5 = SelectedComboKey(_cmbCjPunctStyle, "");
            string origSimPunct5 = SelectedComboKey(_cmbSimplexPunctStyle, "");
            string origCj5Enc = EffectiveCharacterSetKey(_cmbCjCharSet);
            string origSim5Enc = EffectiveCharacterSetKey(_cmbSimplexCharSet);
            string origPunct3 = _genericDocs["Generic-cj-cin"].GetString("UseOverrideTable", "");
            string origSimPunct3 = _genericDocs["Generic-simplex-cin"].GetString("UseOverrideTable", "");
            string origCj3Enc = _genericDocs["Generic-cj-cin"].GetString("UseCharactersSupportedByEncoding", "BIG5-HKSCS");
            string origSim3Enc = _genericDocs["Generic-simplex-cin"].GetString("UseCharactersSupportedByEncoding", "BIG5-HKSCS");
            SelectComboByKey(_cmbCjPunctStyle, "Punctuations-cj-mixedwidth-cin");
            SelectComboByKey(_cmbSimplexPunctStyle, "Punctuations-cj-halfwidth-cin");
            SelectCharacterSetCombo(_cmbCjCharSet, "");
            SelectCharacterSetCombo(_cmbSimplexCharSet, "BIG-5");
            bool gen5Isolated =
                _genericDocs["Generic-cj5-hk-cin"].GetString("UseOverrideTable", "") == "Punctuations-cj-mixedwidth-cin" &&
                _genericDocs["Generic-cj-cin"].GetString("UseOverrideTable", "") == origPunct3 &&
                _genericDocs["Generic-simplex5-hk-cin"].GetString("UseOverrideTable", "") == "Punctuations-cj-halfwidth-cin" &&
                _genericDocs["Generic-simplex-cin"].GetString("UseOverrideTable", "") == origSimPunct3 &&
                _genericDocs["Generic-cj5-hk-cin"].GetString("UseCharactersSupportedByEncoding", "BAD") == "" &&
                _genericDocs["Generic-simplex5-hk-cin"].GetString("UseCharactersSupportedByEncoding", "BAD") == "BIG-5" &&
                _genericDocs["Generic-cj-cin"].GetString("UseCharactersSupportedByEncoding", "BAD") == origCj3Enc &&
                _genericDocs["Generic-simplex-cin"].GetString("UseCharactersSupportedByEncoding", "BAD") == origSim3Enc;
            // Verify custom non-preset UseCharactersSupportedByEncoding preservation via Tag without mutating Items
            SelectCharacterSetCombo(_cmbCjCharSet, "CUSTOM-ENC");
            bool customEncPreserved =
                _cmbCjCharSet.SelectedIndex == -1 &&
                string.Equals(EffectiveCharacterSetKey(_cmbCjCharSet), "CUSTOM-ENC", StringComparison.Ordinal);
            SelectComboByKey(_cmbCjPunctStyle, origPunct5);
            SelectComboByKey(_cmbSimplexPunctStyle, origSimPunct5);
            SelectCharacterSetCombo(_cmbCjCharSet, origCj5Enc);
            SelectCharacterSetCombo(_cmbSimplexCharSet, origSim5Enc);
            if (!gen5Isolated || !customEncPreserved) return false;

            SelectComboByKey(_cmbCjGeneration, "3");
            if (_chkSimplexDynamicFreq.Checked) return false; // Classic Quick 3 defaults to fixed order
            SelectComboByKey(_cmbCjPunctStyle, "Punctuations-cj-halfwidth-cin");
            SelectComboByKey(_cmbSimplexPunctStyle, "Punctuations-cj-mixedwidth-cin");
            SelectCharacterSetCombo(_cmbCjCharSet, "");
            bool gen3UpdatedOnlyGen3 =
                _genericDocs["Generic-cj-cin"].GetString("UseOverrideTable", "") == "Punctuations-cj-halfwidth-cin" &&
                _genericDocs["Generic-cj5-hk-cin"].GetString("UseOverrideTable", "") == origPunct5 &&
                _genericDocs["Generic-simplex-cin"].GetString("UseOverrideTable", "") == "Punctuations-cj-mixedwidth-cin" &&
                _genericDocs["Generic-simplex5-hk-cin"].GetString("UseOverrideTable", "") == origSimPunct5 &&
                _genericDocs["Generic-cj-cin"].GetString("UseCharactersSupportedByEncoding", "BAD") == "" &&
                _genericDocs["Generic-cj5-hk-cin"].GetString("UseCharactersSupportedByEncoding", "BAD") == origCj5Enc;
            SelectComboByKey(_cmbCjPunctStyle, origPunct3);
            SelectComboByKey(_cmbSimplexPunctStyle, origSimPunct3);
            SelectCharacterSetCombo(_cmbCjCharSet, origCj3Enc);
            SelectComboByKey(_cmbCjGeneration, origCjGen);
            if (!gen3UpdatedOnlyGen3) return false;

            // 2b. Cantonese & Generic tab punctuation style controls
            SelectPage(_tabCantonese);
            string origCantoPunct = SelectedComboKey(_cmbCantoPunctStyle, "");
            SelectComboByKey(_cmbCantoPunctStyle, "Punctuations-cj-halfwidth-cin");
            bool cantoPunctOk = SelectedComboKey(_cmbCantoPunctStyle, "") == "Punctuations-cj-halfwidth-cin";
            SelectComboByKey(_cmbCantoPunctStyle, origCantoPunct);
            if (!cantoPunctOk) return false;

            SelectPage(_tabGeneric);
            if (_lstGenericModules.Items.Count > 0)
            {
                int origGenIdx = _lstGenericModules.SelectedIndex;
                int targetGenIdx = 0;
                string targetSimId = _activeSimplexModuleId;
                for (int i = 0; i < _lstGenericModules.Items.Count; ++i)
                {
                    ModuleListItem item = _lstGenericModules.Items[i] as ModuleListItem;
                    if (item != null && string.Equals(item.Id, targetSimId, StringComparison.Ordinal))
                    {
                        targetGenIdx = i;
                        break;
                    }
                }
                _lstGenericModules.SelectedIndex = targetGenIdx;
                string genId = _activeGenericModuleId;
                string origGenPunct = _genericDocs[genId].GetString("UseOverrideTable", "");
                SelectComboByKey(_cmbGenPunctStyle, "Punctuations-cj-halfwidth-cin");
                bool genPunctOk = _genericDocs[genId].GetString("UseOverrideTable", "") == "Punctuations-cj-halfwidth-cin" &&
                    (!string.Equals(genId, targetSimId, StringComparison.Ordinal) ||
                     SelectedComboKey(_cmbSimplexPunctStyle, "") == "Punctuations-cj-halfwidth-cin");
                SelectComboByKey(_cmbGenPunctStyle, origGenPunct);
                if (origGenIdx >= 0 && origGenIdx < _lstGenericModules.Items.Count)
                {
                    _lstGenericModules.SelectedIndex = origGenIdx;
                }
                if (!genPunctOk) return false;
            }

            // 3. Independent TraditionalMandarin layout & BopomofoCorrection & Appearance toggles
            SelectPage(_tabPhonetic);
            SelectComboByKey(_cmbBpmfLayout, "ETen");
            SelectComboByKey(_cmbTradBpmfLayout, "Hsu");
            _chkTradAllowNonBig5.Checked = false;
            _chkBopomofoCorrection.Checked = true;
            SelectPage(_tabAppearance);
            _chkTransparentBar.Checked = true;
            _chkFloatingInputBuffer.Checked = true;
            _chkKeyboardFollowCursor.Checked = false;
            // Verify custom #RRGGBB, #RGB, and legacy Yahoo! KeyKey "Color <argb>" / "Color <r> <g> <b>" handling without popping ColorDialog
            SelectCandidateColorCombo(_cmbHighlightColor, _swatchHighlightColor, "#10B981", v => _prevHighlightColorKey = v);
            SelectCandidateColorCombo(_cmbCandBgColor, _swatchCandBgColor, "Color -16711936", v => _prevCandBgColorKey = v);
            SelectCandidateColorCombo(_cmbCandTextColor, _swatchCandTextColor, "#f80", v => _prevCandTextColorKey = v);
            Color parsedTriplet;
            bool customColorOk =
                EffectiveCandidateColorKey(_cmbHighlightColor) == "#10B981" &&
                SelectedComboKey(_cmbHighlightColor, "") == "__custom__" &&
                EffectiveCandidateColorKey(_cmbCandBgColor) == "#00FF00" &&
                SelectedComboKey(_cmbCandBgColor, "") == "__custom__" &&
                EffectiveCandidateColorKey(_cmbCandTextColor) == "#FF8800" &&
                SelectedComboKey(_cmbCandTextColor, "") == "__custom__" &&
                TryParseCandidateColorValue("Color 16 185 129", out parsedTriplet) &&
                parsedTriplet.R == 16 && parsedTriplet.G == 185 && parsedTriplet.B == 129;
            if (!customColorOk) return false;
            // Seed legacy BackgroundColor/TextColor keys so SaveSettings() proves they are retired cleanly on save.
            _generalDoc.SetString("BackgroundColor", "#111827");
            _generalDoc.SetString("TextColor", "#F9FAFB");
            SelectCandidateColorCombo(_cmbHighlightColor, _swatchHighlightColor, "Blue", v => _prevHighlightColorKey = v);
            SelectCandidateColorCombo(_cmbCandBgColor, _swatchCandBgColor, "Black", v => _prevCandBgColorKey = v);
            SelectCandidateColorCombo(_cmbCandTextColor, _swatchCandTextColor, "White", v => _prevCandTextColorKey = v);

            // 4. EditPhraseDialog creation & polyphone ComboBox population
            using (Form editDlg = CreateEditPhraseDialog(new PhraseRowKey("\u597D\u884C", "\u7CB5:hou,haang")))
            {
                if (editDlg == null) return false;
            }
            return true;
        }

        public void DumpUiAuditPngsForTest(string outDir, string prefix = null)
        {
            Directory.CreateDirectory(outDir);
            string pfx = !string.IsNullOrEmpty(prefix)
                ? prefix
                : (string.Equals(_lang, "en", StringComparison.OrdinalIgnoreCase) ? "prefs_en_150_" : "prefs_150_");
            string[] names = new[]
            {
                pfx + "tab0_general.png",
                pfx + "tab1_cantonese.png",
                pfx + "tab2_cangjie.png",
                pfx + "tab3_generic.png",
                pfx + "tab4_phonetic.png",
                pfx + "tab5_phrases.png",
                pfx + "tab6_snippets.png",
                pfx + "tab7_appearance.png",
                pfx + "tab8_about.png"
            };
            try
            {
                WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);
                for (int i = 0; i < _pages.Count && i < names.Length; ++i)
                {
                    SelectPageByIndexForTest(i);
                    PerformLayout();
                    Application.DoEvents();
                    using (var bmp = new Bitmap(Width, Height))
                    {
                        DrawToBitmap(bmp, new Rectangle(0, 0, Width, Height));
                        bmp.Save(Path.Combine(outDir, names[i]), System.Drawing.Imaging.ImageFormat.Png);
                    }
                }
                // Also capture Tab 8 in Update Available state (v1.0.7) for visual audit of all 3 update buttons
                SelectPage(_tabAbout);
                SetSimulatedUpdateAvailableForTest("1.0.7", "https://github.com/keithligh/KeyKeyWin/releases/tag/v1.0.7");
                PerformLayout();
                Application.DoEvents();
                using (var bmp = new Bitmap(Width, Height))
                {
                    DrawToBitmap(bmp, new Rectangle(0, 0, Width, Height));
                    bmp.Save(Path.Combine(outDir, pfx + "tab8_about_update_available.png"), System.Drawing.Imaging.ImageFormat.Png);
                }
                ResetUpdateUiForTest();
                using (Form editDlg = CreateEditPhraseDialog(new PhraseRowKey("\u771F\u4FC2", "\u7CB5:zan,hai")))
                {
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(editDlg);
                        editDlg.PerformLayout();
                        Application.DoEvents();
                        using (var bmp = new Bitmap(editDlg.Width, editDlg.Height))
                        {
                            editDlg.DrawToBitmap(bmp, new Rectangle(0, 0, editDlg.Width, editDlg.Height));
                            bmp.Save(Path.Combine(outDir, pfx + "edit_phrase_dialog.png"), System.Drawing.Imaging.ImageFormat.Png);
                        }
                    }
                    finally
                    {
                        editDlg.Hide();
                    }
                }
                WinFormsDpiHelper.DpiFontBag unusedExclFonts;
                using (Form exclDlg = CreateExcludedPhrasesDialog(out unusedExclFonts))
                {
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(exclDlg);
                        exclDlg.PerformLayout();
                        Application.DoEvents();
                        using (var bmp = new Bitmap(exclDlg.Width, exclDlg.Height))
                        {
                            exclDlg.DrawToBitmap(bmp, new Rectangle(0, 0, exclDlg.Width, exclDlg.Height));
                            bmp.Save(Path.Combine(outDir, pfx + "excluded_phrases_dialog.png"), System.Drawing.Imaging.ImageFormat.Png);
                        }
                    }
                    finally
                    {
                        exclDlg.Hide();
                    }
                }
            }
            finally
            {
                Hide();
            }
        }

        public void DumpLiveRescaledCrit02PngsForTest(string outDir, string tag)
        {
            Directory.CreateDirectory(outDir);
            try
            {
                WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);

                // Capture ExcludedPhrasesDialog after genuine live 1.0x -> 1.5x DPI rescale (CRIT-02 surface #2)
                WinFormsDpiHelper.DpiFontBag exclFonts;
                using (Form exclDlg = CreateExcludedPhrasesDialog(out exclFonts))
                {
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(exclDlg);
                        float exclScale = 1.0f;
                        WinFormsDpiHelper.RescaleFormForTest(exclDlg, 1.0f, 1.5f, ref exclScale, exclFonts, 460, 320, null);
                        exclDlg.PerformLayout();
                        Application.DoEvents();
                        using (var bmp = new Bitmap(Math.Max(1, exclDlg.Width), Math.Max(1, exclDlg.Height)))
                        {
                            exclDlg.DrawToBitmap(bmp, new Rectangle(0, 0, bmp.Width, bmp.Height));
                            bmp.Save(Path.Combine(outDir, "prefs_" + tag + "_rescaled_100_to_150_excluded_phrases.png"), System.Drawing.Imaging.ImageFormat.Png);
                        }
                    }
                    finally
                    {
                        exclDlg.Hide();
                    }
                }

                // Capture Tab 5 (_phraseGrid) after genuine live 1.0x -> 1.5x DPI rescale (CRIT-02 surface #1)
                WinFormsDpiHelper.RescaleFormForTest(this, 1.0f, 1.5f, ref _dpiScale, _fonts, 840, 620, () =>
                {
                    RefreshDpiBitmaps();
                    FitAllComboBoxes();
                    FitModuleListExactRows();
                    if (_previewPanel != null) _previewPanel.Invalidate();
                });
                SelectPageByIndexForTest(5);
                PerformLayout();
                Application.DoEvents();
                using (var bmp = new Bitmap(Math.Max(1, Width), Math.Max(1, Height)))
                {
                    DrawToBitmap(bmp, new Rectangle(0, 0, bmp.Width, bmp.Height));
                    bmp.Save(Path.Combine(outDir, "prefs_" + tag + "_rescaled_100_to_150_tab5_phrases.png"), System.Drawing.Imaging.ImageFormat.Png);
                }
            }
            finally
            {
                Hide();
            }
        }

        public void SetCantoneseAdvancedForTest(bool dynamicFreq, bool numericTones)
        {
            _chkCantoDynamicFreq.Checked = dynamicFreq;
            _chkCantoNumericTones.Checked = numericTones;
        }

        public void SetPerImSpaceModesForTest(bool cantoSendFirst, bool blendedSendFirst, bool pinyinSendFirst)
        {
            SelectComboByKey(_cmbCantoSpaceMode, cantoSendFirst ? "SendCandidate" : "NextPage");
            SelectComboByKey(_cmbBlendedSpaceMode, blendedSendFirst ? "SendCandidate" : "NextPage");
            SelectComboByKey(_cmbPinyinSpaceMode, pinyinSendFirst ? "SendCandidate" : "NextPage");
        }

        public bool MatchesPerImSpaceModesForTest(bool cantoSendFirst, bool blendedSendFirst, bool pinyinSendFirst)
        {
            return string.Equals(SelectedComboKey(_cmbCantoSpaceMode, ""), cantoSendFirst ? "SendCandidate" : "NextPage", StringComparison.Ordinal) &&
                   string.Equals(SelectedComboKey(_cmbBlendedSpaceMode, ""), blendedSendFirst ? "SendCandidate" : "NextPage", StringComparison.Ordinal) &&
                   string.Equals(SelectedComboKey(_cmbPinyinSpaceMode, ""), pinyinSendFirst ? "SendCandidate" : "NextPage", StringComparison.Ordinal);
        }

        public void SelectCangjieGenerationForTest(string gen)
        {
            SelectComboByKey(_cmbCjGeneration, string.Equals(gen, "3", StringComparison.Ordinal) ? "3" : "5");
        }

        public bool IsCangjieGenerationBoundToForTest(string expectedGen)
        {
            bool wantGen3 = string.Equals(expectedGen, "3", StringComparison.Ordinal);
            string wantCjId = wantGen3 ? "Generic-cj-cin" : "Generic-cj5-hk-cin";
            string wantSimId = wantGen3 ? "Generic-simplex-cin" : "Generic-simplex5-hk-cin";
            return SelectedComboKey(_cmbCjGeneration, "") == (wantGen3 ? "3" : "5") &&
                   string.Equals(_activeCjModuleId, wantCjId, StringComparison.Ordinal) &&
                   string.Equals(_activeSimplexModuleId, wantSimId, StringComparison.Ordinal) &&
                   _genericDocs.ContainsKey(wantCjId) && ReferenceEquals(_cjDoc, _genericDocs[wantCjId]) &&
                   _genericDocs.ContainsKey(wantSimId) && ReferenceEquals(_simplexDoc, _genericDocs[wantSimId]);
        }

        public void SetCangjieCharSetForTest(string enc)
        {
            SelectCharacterSetCombo(_cmbCjCharSet, enc ?? string.Empty);
        }

        public string GetCangjieCharSetForTest()
        {
            return EffectiveCharacterSetKey(_cmbCjCharSet);
        }

        public bool SelectPageByIndexForTest(int index)
        {
            if (index < 0 || index >= _pages.Count) return false;
            SelectPage(_pages[index]);
            return _activePage == _pages[index];
        }

        public bool IsApplyEnabledForTest()
        {
            return _isDirty && _btnApply != null && _btnApply.Enabled;
        }

        public void SetCantoneseOptionsForTest(string scheme, bool fuzzy, bool abbrev = false, bool mixedAbbrev = false)
        {
            SelectComboByKey(_cmbCantoScheme, string.IsNullOrEmpty(scheme) ? "NewYale" : scheme);
            _chkCantoFuzzy.Checked = fuzzy;
            _chkCantoInitialAbbrev.Checked = abbrev;
            _chkCantoMixedAbbrev.Checked = mixedAbbrev;
        }

        public void SetHanyuPinyinOptionsForTest(string selKeys, string punctStyle, bool numericTones, bool dynamicFreq, bool escClears, bool shiftUpper)
        {
            if (!string.IsNullOrEmpty(selKeys))
            {
                int idx = _cmbPinyinSelKeys.Items.IndexOf(selKeys);
                if (idx >= 0) _cmbPinyinSelKeys.SelectedIndex = idx;
            }
            SelectPunctuationStyleCombo(_cmbPinyinPunctStyle, punctStyle ?? string.Empty);
            _chkPinyinNumericTones.Checked = numericTones;
            _chkPinyinDynamicFreq.Checked = dynamicFreq;
            _chkPinyinEscClears.Checked = escClears;
            _chkPinyinShiftUppercase.Checked = shiftUpper;
        }

        public void SetReverseLookupForTest(string reverseLookupId)
        {
            SelectComboByKey(_cmbReverseLookup, reverseLookupId ?? string.Empty);
        }

        public bool IsPhraseGridLoadedForTest()
        {
            return _phraseGridLoaded;
        }

        public bool AreBuiltInSnippetsLoadedForTest()
        {
            return _builtInSnippetsLoaded;
        }

        public void AddUserCannedSnippetForTest(string categoryName, bool isButtonList, string snippetText)
        {
            EnsureBuiltInSnippetsLoaded();
            CannedCategoryEntry cat = null;
            for (int i = 0; i < _userCannedCategories.Count; ++i)
            {
                if (string.Equals(_userCannedCategories[i].Name, categoryName, StringComparison.Ordinal))
                {
                    cat = _userCannedCategories[i];
                    break;
                }
            }
            if (cat == null)
            {
                cat = new CannedCategoryEntry(categoryName, isButtonList);
                _userCannedCategories.Add(cat);
            }
            cat.IsButtonList = isButtonList;
            if (!string.IsNullOrEmpty(snippetText))
                cat.Items.Add(snippetText);
            _userCannedDirty = true;
            MarkDirty();
            PopulateSnippetsList(categoryName);
        }

        public bool TestToolbarArrowNavigationForTest()
        {
            if (_toolbarButtons.Count < 2) return false;
            IntPtr formHandle = Handle;
            if (formHandle == IntPtr.Zero) return false;
            for (int i = 0; i < _toolbarButtons.Count; ++i)
            {
                if (_toolbarButtons[i].Handle == IntPtr.Zero) return false;
            }
            ToolbarTabButton first = _toolbarButtons[0];
            if (!first.AcceptsInputKeyForTest(Keys.Right) ||
                !first.AcceptsInputKeyForTest(Keys.Left) ||
                first.AcceptsInputKeyForTest(Keys.Tab))
            {
                return false;
            }
            SelectPage(_pages[0]);
            Program.SendKeyDownForTest(first.Handle, Keys.Right);
            if (_activePage != _pages[1])
            {
                return false;
            }
            Program.SendKeyDownForTest(_toolbarButtons[1].Handle, Keys.Left);
            return _activePage == _pages[0];
        }

        public bool TestSnippetDirtyStateForTest()
        {
            ClearDirty();
            if (IsApplyEnabledForTest()) return false;

            // Unsuccessful/no-op snippet add must NOT mark the form dirty.
            _txtNewSnippetItem.Text = "   ";
            AddSnippetItem();
            if (IsApplyEnabledForTest()) return false;

            // Add category -> dirty
            _txtNewSnippetCategory.Text = "SelfTestCat";
            AddSnippetCategory();
            if (!IsApplyEnabledForTest()) return false;

            // Add two items -> dirty
            ClearDirty();
            _txtNewSnippetItem.Text = "Alpha";
            AddSnippetItem();
            if (!IsApplyEnabledForTest()) return false;

            ClearDirty();
            _txtNewSnippetItem.Text = "Beta";
            AddSnippetItem();
            if (!IsApplyEnabledForTest()) return false;

            // Out-of-bounds move (index 0 up) -> no-op must NOT mark dirty
            ClearDirty();
            _lstSnippetItems.SelectedIndex = 0;
            MoveSelectedSnippetItem(-1);
            if (IsApplyEnabledForTest()) return false;

            // Valid reorder (index 1 up) -> dirty
            _lstSnippetItems.SelectedIndex = 1;
            MoveSelectedSnippetItem(-1);
            if (!IsApplyEnabledForTest()) return false;

            // Delete item -> dirty
            ClearDirty();
            _lstSnippetItems.SelectedIndex = 0;
            RemoveSelectedSnippetItem();
            if (!IsApplyEnabledForTest()) return false;

            // Remove category -> dirty
            ClearDirty();
            RemoveSelectedSnippetCategory();
            if (!IsApplyEnabledForTest()) return false;

            ClearDirty();
            _userCannedDirty = false;
            return true;
        }

        public bool TestSandboxAndPreviewForTest()
        {
            if (_txtLiveSandbox == null || !_txtLiveSandbox.Multiline || !_txtLiveSandbox.AcceptsReturn)
            {
                return false;
            }
            if (_previewPanel == null)
            {
                return false;
            }
            string origTheme = SelectedComboKey(_cmbTheme, "Auto");
            string origOrient = SelectedComboKey(_cmbCandOrientation, "vertical");
            decimal origFont = _numFontSize.Value;
            bool wasDirty = _isDirty;
            _suppressDirty = true;
            try
            {
                string[] themes = new[] { "Auto", "Dark", "Light", "Classic" };
                bool[] orientations = new[] { false, true };
                foreach (string t in themes)
                {
                    SelectComboByKey(_cmbTheme, t);
                    foreach (bool h in orientations)
                    {
                        SelectComboByKey(_cmbCandOrientation, h ? "horizontal" : "vertical");
                        _numFontSize.Value = 24;
                        using (var bmp = new Bitmap(420, 180))
                        {
                            _previewPanel.Size = new Size(420, 180);
                            _previewPanel.DrawToBitmap(bmp, new Rectangle(0, 0, bmp.Width, bmp.Height));
                        }
                    }
                }
                SelectComboByKey(_cmbTheme, origTheme);
                SelectComboByKey(_cmbCandOrientation, origOrient);
                _numFontSize.Value = origFont;
            }
            finally
            {
                _suppressDirty = false;
                if (!wasDirty) ClearDirty();
            }
            return true;
        }

        public string GetAssociatedPhraseModeForTest()
        {
            return PlistStore.NormalizeAssociatedPhraseMode(SelectedComboKey(_cmbAssociatedPhraseMode, "Cantonese"));
        }

        public void SetAssociatedPhraseEnabledForTest(bool enabled)
        {
            if (_chkAssociatedPhrase != null)
            {
                _chkAssociatedPhrase.Checked = enabled;
            }
        }

        public void SetAssociatedPhraseModeForTest(string modeKey)
        {
            if (_cmbAssociatedPhraseMode != null)
            {
                SelectComboByKey(_cmbAssociatedPhraseMode, PlistStore.NormalizeAssociatedPhraseMode(modeKey));
            }
        }

        public bool TryStageCustomAssociatedPhrasesFileForTest(string sourcePath, out string error)
        {
            return TryStageCustomAssociatedPhrasesFromFile(sourcePath, out error);
        }

        public bool IsClearCustomAssociatedPhrasesEnabledForTest()
        {
            return _btnClearCustomAssoc != null && _btnClearCustomAssoc.Enabled;
        }

        public void ClearCustomAssociatedPhrasesForTest()
        {
            ClearCustomAssociatedPhrasesInteractive();
        }

        public int GetCustomAssociatedPhraseHeadCountForTest()
        {
            return _pendingCustomAssocHeadCount;
        }

        public void SetEnableEnglishTranslationForTest(bool enabled)
        {
            if (_chkEnableEnglishTranslation != null)
            {
                _chkEnableEnglishTranslation.Checked = enabled;
            }
        }

        public bool IsEnableEnglishTranslationCheckedForTest()
        {
            return _chkEnableEnglishTranslation != null && _chkEnableEnglishTranslation.Checked;
        }

        public void SetBlendedMixedCangjieGenerationForTest(string gen)
        {
            if (_cmbBlendedCjGen != null)
            {
                SelectComboByKey(_cmbBlendedCjGen, gen);
            }
        }

        public bool TryStageCustomEnglishTranslationFileForTest(string sourcePath, out string error)
        {
            return TryStageCustomEnglishTranslationFromFile(sourcePath, out error);
        }

        public void ClearCustomEnglishTranslationForTest()
        {
            ClearCustomEnglishTranslationInteractive();
        }

        public int GetCustomEnglishTranslationWordCountForTest()
        {
            return _pendingCustomEnglishWordCount;
        }

        public bool TestKeyKeySoulAndHkFidelityUiForTest()
        {
            // 1. Verify HK-first toolbar order & icon ID mapping (index 5 stays Phrases)
            if (_pages.Count != 9 || _pages[0] != _tabGeneral || _pages[1] != _tabCantonese ||
                _pages[2] != _tabCangjieSimplex || _pages[3] != _tabGeneric || _pages[4] != _tabPhonetic ||
                _pages[5] != _tabPhrases || _pages[6] != _tabSnippets || _pages[7] != _tabAppearance ||
                _pages[8] != _tabAbout)
            {
                return false;
            }
            int[] expectedIconIds = new[] { 0, 1, 3, 4, 2, 5, 6, 7, 8 };
            if (_toolbarIconIds.Count != expectedIconIds.Length) return false;
            for (int i = 0; i < expectedIconIds.Length; ++i)
            {
                if (_toolbarIconIds[i] != expectedIconIds[i]) return false;
            }

            // 2. Verify HK-first Module Management order (including RelaxHK, NewYale, Quick 3 & Cangjie 3) & exact whole-row height
            int modItemH = Math.Max(1, _chkModules.ItemHeight);
            if (_chkModules.IntegralHeight ||
                _chkModules.Height < modItemH * 5 ||
                _moduleListIds.Count < CinHelper.BuiltInOrderedModuleIds.Length)
            {
                return false;
            }
            for (int mi = 0; mi < CinHelper.BuiltInOrderedModuleIds.Length; ++mi)
            {
                if (!string.Equals(_moduleListIds[mi], CinHelper.BuiltInOrderedModuleIds[mi], StringComparison.Ordinal))
                {
                    return false;
                }
            }
            string mixModLabel = _chkModules.Items.Count > 1 && _chkModules.Items[1] != null ? _chkModules.Items[1].ToString() : string.Empty;
            if (mixModLabel.IndexOf("混合輸入", StringComparison.Ordinal) < 0 &&
                mixModLabel.IndexOf("混合输入", StringComparison.Ordinal) < 0 &&
                mixModLabel.IndexOf("Mixed", StringComparison.Ordinal) < 0)
            {
                return false;
            }

            string nyModLabel = _chkModules.Items.Count > 2 && _chkModules.Items[2] != null ? _chkModules.Items[2].ToString() : string.Empty;
            string expectedNyTag = T("單字碼表", "单字码表", "Single-Char Table");
            if (nyModLabel.IndexOf(expectedNyTag, StringComparison.Ordinal) < 0)
            {
                return false;
            }

            string rhkModLabel = _chkModules.Items.Count > 3 && _chkModules.Items[3] != null ? _chkModules.Items[3].ToString() : string.Empty;
            if ((rhkModLabel.IndexOf("鬆馳耶魯", StringComparison.Ordinal) < 0 &&
                 rhkModLabel.IndexOf("松驰耶鲁", StringComparison.Ordinal) < 0 &&
                 rhkModLabel.IndexOf("RelaxHK", StringComparison.Ordinal) < 0) ||
                rhkModLabel.IndexOf("鬆馳粵拼", StringComparison.Ordinal) >= 0 ||
                rhkModLabel.IndexOf("松驰粤拼", StringComparison.Ordinal) >= 0)
            {
                return false;
            }

            // 2b. Verify Generic-NewYale-cin absent-key suppression, upgrade safety, and explicit empty []
            PlistDocument savedGenDoc = _generalDoc;
            string savedPrimaryIm = SelectedComboKey(_cmbPrimaryIm, PlistStore.DefaultPrimaryInputMethod);
            bool prevSupDirty = _suppressDirty;
            _suppressDirty = true;
            try
            {
                _generalDoc = new PlistDocument();
                PopulateModuleManagementList();
                bool nySupFresh = !IsModuleEnabledForTest("Generic-NewYale-cin");
                _generalDoc.SetString("PrimaryInputMethod", "Generic-NewYale-cin");
                PopulateModuleManagementList();
                bool nyUpgKept = IsModuleEnabledForTest("Generic-NewYale-cin");
                _generalDoc = new PlistDocument();
                _generalDoc.SetArray("ModulesSuppressedFromUI", new List<string>());
                PopulateModuleManagementList();
                bool nyEmptyKept = IsModuleEnabledForTest("Generic-NewYale-cin");
                if (!nySupFresh || !nyUpgKept || !nyEmptyKept) return false;
            }
            finally
            {
                _generalDoc = savedGenDoc;
                PopulateModuleManagementList();
                SelectComboByKey(_cmbPrimaryIm, savedPrimaryIm);
                _suppressDirty = prevSupDirty;
            }

            // 3. Verify 1st-time safe global shortcut defaults (Shift toggle, Ctrl+Alt+S, Ctrl+Alt+G, OneKey all OFF)
            //    and SmartCantonese/Mixed/Pinyin defaults (Smart Cantonese Settings heading, NewYale #1 default, Jyutping last #5,
            //    ReverseLookup Jyutping last built-in, all 3 SmartCantonese helpers default ON, Shift+Letter uppercase,
            //    dynamic frequency, per-IME Space=NextPage, floating bar, Phrases scope note)
            Label cantoHeadingLbl = (_tabCantonese.Controls.Count > 0 && _tabCantonese.Controls[0].Controls.Count > 0)
                ? (_tabCantonese.Controls[0].Controls[0] as Label)
                : null;
            string expectedCantoHeading = T("智慧粵語設定", "智慧粤语设置", "Smart Cantonese Settings");
            if (cantoHeadingLbl == null || !string.Equals(cantoHeadingLbl.Text, expectedCantoHeading, StringComparison.Ordinal) ||
                _chkShiftToggle.Checked || _chkCapsLockAlpha.Checked ||
                SelectedComboKey(_cmbSimpToggleKey, "BAD") != "" ||
                SelectedComboKey(_cmbRepeatCommitKey, "BAD") != "" ||
                SelectedComboKey(_cmbOneKeyTrigger, "BAD") != "" ||
                _cmbCantoScheme.Items.Count != 5 ||
                !string.Equals(((KeyValuePair<string, string>)_cmbCantoScheme.Items[0]).Key, "NewYale", StringComparison.Ordinal) ||
                !string.Equals(((KeyValuePair<string, string>)_cmbCantoScheme.Items[4]).Key, "Jyutping", StringComparison.Ordinal) ||
                SelectedComboKey(_cmbCantoScheme, "") != "NewYale" ||
                !_chkCantoFuzzy.Checked ||
                !_chkCantoInitialAbbrev.Checked ||
                !_chkCantoMixedAbbrev.Checked ||
                !_chkCantoShiftUppercase.Checked || !_chkCantoDynamicFreq.Checked ||
                _chkCantoNumericTones.Checked || !_chkShowFloatingBar.Checked ||
                SelectedComboKey(_cmbCantoSpaceMode, "") != "NextPage" ||
                _cmbBlendedSpaceMode == null || SelectedComboKey(_cmbBlendedSpaceMode, "") != "NextPage" ||
                _cmbPinyinSpaceMode == null || SelectedComboKey(_cmbPinyinSpaceMode, "") != "NextPage" ||
                _lblPhraseScopeNote == null || string.IsNullOrWhiteSpace(_lblPhraseScopeNote.Text)) return false;
            int revJpIdx = -1;
            int revCj3Idx = -1;
            int revCj5Idx = -1;
            int revBuiltInCount = 0;
            for (int ri = 0; ri < _cmbReverseLookup.Items.Count; ++ri)
            {
                var rkv = (KeyValuePair<string, string>)_cmbReverseLookup.Items[ri];
                if (rkv.Key == "ReverseLookup-Cantonese-Jyutping") revJpIdx = ri;
                if (rkv.Key == "ReverseLookup-Generic-cj-cin") revCj3Idx = ri;
                if (rkv.Key == "ReverseLookup-Generic-cj5-hk-cin") revCj5Idx = ri;
                if (rkv.Key == "ReverseLookup-Generic-Relaxhk-cin" &&
                    (rkv.Value.IndexOf("鬆馳粵拼", StringComparison.Ordinal) >= 0 ||
                     rkv.Value.IndexOf("松驰粤拼", StringComparison.Ordinal) >= 0))
                {
                    return false;
                }
                if (!rkv.Key.StartsWith("ReverseLookup-Generic-", StringComparison.Ordinal) ||
                    rkv.Key == "ReverseLookup-Generic-NewYale-cin" ||
                    rkv.Key == "ReverseLookup-Generic-Relaxhk-cin" ||
                    rkv.Key == "ReverseLookup-Generic-cj5-hk-cin" ||
                    rkv.Key == "ReverseLookup-Generic-cj-cin" ||
                    rkv.Key == "ReverseLookup-Generic-stroke5-cin")
                {
                    revBuiltInCount++;
                }
            }
            if (revJpIdx != revBuiltInCount - 1 || revCj3Idx < 0 || revCj5Idx < 0 || revCj3Idx >= revCj5Idx) return false;

            // 3b. Verify bundled Keith Li RelaxHK & NewYale remarks and live auto-compose defaults in Generic tab
            SelectPage(_tabGeneric);
            if (!SelectGenericModuleForTest("Generic-Relaxhk-cin") ||
                _lblGenericSubtitle == null ||
                _lblGenericSubtitle.Text.IndexOf("Keith Li", StringComparison.Ordinal) < 0 ||
                (_lblGenericSubtitle.Text.IndexOf("Yale", StringComparison.OrdinalIgnoreCase) < 0 &&
                 _lblGenericSubtitle.Text.IndexOf("耶魯", StringComparison.Ordinal) < 0 &&
                 _lblGenericSubtitle.Text.IndexOf("耶鲁", StringComparison.Ordinal) < 0) ||
                _lblGenericSubtitle.Text.IndexOf("粵拼", StringComparison.Ordinal) >= 0 ||
                _lblGenericSubtitle.Text.IndexOf("粤拼", StringComparison.Ordinal) >= 0 ||
                !_chkGenAutoCompose.Checked ||
                IsStroke5NumpadGroupVisibleForTest())
            {
                return false;
            }
            if (!SelectGenericModuleForTest("Generic-NewYale-cin") ||
                _lblGenericSubtitle == null ||
                (_lblGenericSubtitle.Text.IndexOf("Yale", StringComparison.OrdinalIgnoreCase) < 0 &&
                 _lblGenericSubtitle.Text.IndexOf("耶魯", StringComparison.Ordinal) < 0 &&
                 _lblGenericSubtitle.Text.IndexOf("耶鲁", StringComparison.Ordinal) < 0) ||
                !_chkGenAutoCompose.Checked ||
                IsStroke5NumpadGroupVisibleForTest())
            {
                return false;
            }
            if (!SelectGenericModuleForTest("Generic-stroke5-cin") ||
                _lblGenericSubtitle == null ||
                _lblGenericSubtitle.Text.IndexOf("jklui", StringComparison.OrdinalIgnoreCase) < 0 ||
                _lblGenericSubtitle.Text.IndexOf("uiojkl", StringComparison.OrdinalIgnoreCase) < 0 ||
                !_chkGenAutoCompose.Checked ||
                !IsStroke5NumpadGroupVisibleForTest() ||
                _chkGenStroke5Uiojkl == null ||
                _chkGenStroke5Uiojkl.Checked ||
                _chkGenStroke5Numpad == null ||
                _chkGenStroke5Numpad.Checked)
            {
                return false;
            }
            _chkGenStroke5Uiojkl.Checked = true;
            bool uiojklSaved = _genericDocs["Generic-stroke5-cin"].GetBool("UseUiojklStrokeKeys", false);
            _chkGenStroke5Uiojkl.Checked = false;
            if (!uiojklSaved || _genericDocs["Generic-stroke5-cin"].GetBool("UseUiojklStrokeKeys", false))
            {
                return false;
            }

            // 4. Verify single-home General Associated Phrases gating, Tab 2 -> Tab 0 jump link,
            //    and Cangjie/Quick live generation binding (5代 vs 3代) independently.
            SelectPage(_tabGeneral);
            if (_chkAssociatedPhrase == null || _cmbAssociatedPhraseMode == null || _chkAssociatedPhraseSpacePages == null)
            {
                return false;
            }
            bool origAssoc = _chkAssociatedPhrase.Checked;
            string origAssocMode = SelectedComboKey(_cmbAssociatedPhraseMode, "Cantonese");
            _chkAssociatedPhrase.Checked = true;
            bool assocEnabledOk = _cmbAssociatedPhraseMode.Enabled && _chkAssociatedPhraseSpacePages.Enabled;
            SelectComboByKey(_cmbAssociatedPhraseMode, "Written");
            bool assocModeChanged = SelectedComboKey(_cmbAssociatedPhraseMode, "") == "Written";
            _chkAssociatedPhrase.Checked = false;
            bool assocDisabledOk = !_cmbAssociatedPhraseMode.Enabled && !_chkAssociatedPhraseSpacePages.Enabled;
            _chkAssociatedPhrase.Checked = origAssoc;
            SelectComboByKey(_cmbAssociatedPhraseMode, origAssocMode);
            if (!assocEnabledOk || !assocModeChanged || !assocDisabledOk)
                return false;
            SelectPage(_tabCangjieSimplex);
            if (_lnkGeneralAssocEn == null || !_lnkGeneralAssocEn.Enabled || _lnkGeneralAssocEn.UseMnemonic ||
                _lnkGeneralAssocEn.Links.Count != 1 || !_tabCangjieSimplex.Contains(_lnkGeneralAssocEn) ||
                string.IsNullOrWhiteSpace(_lnkGeneralAssocEn.Text) ||
                _lnkGeneralAssocEn.Text.IndexOf("&&", StringComparison.Ordinal) >= 0 ||
                (string.Equals(_lang, "en", StringComparison.Ordinal) && _lnkGeneralAssocEn.Text.IndexOf('&') < 0))
                return false;
            // Default generation selector must start on Classic Gen 3 ("3") with BIG5-HKSCS selected first
            if (!IsCangjieGenerationBoundToForTest("3") ||
                _cmbCjGeneration.Items.Count < 2 ||
                !string.Equals(((KeyValuePair<string, string>)_cmbCjGeneration.Items[0]).Key, "3", StringComparison.Ordinal) ||
                !string.Equals(((KeyValuePair<string, string>)_cmbCjCharSet.Items[0]).Key, "BIG5-HKSCS", StringComparison.Ordinal) ||
                EffectiveCharacterSetKey(_cmbCjCharSet) != "BIG5-HKSCS" ||
                EffectiveCharacterSetKey(_cmbSimplexCharSet) != "BIG5-HKSCS")
            {
                return false;
            }
            bool origGen3SimDyn = _chkSimplexDynamicFreq.Checked;
            bool origGen3CjDyn = _chkCjDynamicFreq.Checked;
            bool origSimDyn = _genericDocs["Generic-simplex5-hk-cin"].GetBool("UseDynamicFrequency", true);
            _chkCjDynamicFreq.Checked = !origGen3CjDyn;
            bool cjDidNotClobberSimplex = _genericDocs["Generic-simplex-cin"].GetBool("UseDynamicFrequency", false) == origGen3SimDyn;
            _chkCjDynamicFreq.Checked = origGen3CjDyn;
            if (!cjDidNotClobberSimplex) return false;

            _chkSimplexDynamicFreq.Checked = !origGen3SimDyn;
            bool gen3Synced = _genericDocs["Generic-simplex-cin"].GetBool("UseDynamicFrequency", false) == !origGen3SimDyn &&
                              _genericDocs["Generic-simplex5-hk-cin"].GetBool("UseDynamicFrequency", true) == origSimDyn;
            _chkSimplexDynamicFreq.Checked = origGen3SimDyn;
            if (!gen3Synced) return false;

            // Switching to Gen 5 should not mark dirty and should independently edit Quick 5 HK
            ClearDirty();
            SelectComboByKey(_cmbCjGeneration, "5");
            if (IsApplyEnabledForTest() ||
                EffectiveCharacterSetKey(_cmbCjCharSet) != "BIG5-HKSCS" ||
                EffectiveCharacterSetKey(_cmbSimplexCharSet) != "BIG5-HKSCS")
            {
                return false;
            }
            bool origSimSpace = _chkSimplexSpaceFirst.Checked;
            _chkSimplexDynamicFreq.Checked = !origSimDyn;
            _chkSimplexSpaceFirst.Checked = !origSimSpace;
            bool hkSynced = _genericDocs["Generic-simplex5-hk-cin"].GetBool("UseDynamicFrequency", origSimDyn) == !origSimDyn &&
                            _genericDocs["Generic-simplex5-hk-cin"].GetBool("UseSpaceAsFirstCandidateSelectionKey", origSimSpace) == !origSimSpace &&
                            _genericDocs["Generic-simplex-cin"].GetBool("UseDynamicFrequency", false) == origGen3SimDyn;
            _chkSimplexDynamicFreq.Checked = origSimDyn;
            _chkSimplexSpaceFirst.Checked = origSimSpace;
            SelectComboByKey(_cmbCjGeneration, "3");
            if (!hkSynced) return false;

            // Verify v1.0.28 ShiftKeyAlwaysCommitUppercaseCharacters default false + two-way Cangjie/Quick <-> Generic mirror
            if (_chkCjShiftUppercase == null || _chkCjShiftUppercase.Checked ||
                _chkSimplexShiftUppercase == null || _chkSimplexShiftUppercase.Checked ||
                _chkGenShiftUppercase == null)
            {
                return false;
            }
            _chkCjShiftUppercase.Checked = true;
            bool cjShiftSaved = _genericDocs["Generic-cj-cin"].GetBool("ShiftKeyAlwaysCommitUppercaseCharacters", false) &&
                                !_genericDocs["Generic-cj5-hk-cin"].GetBool("ShiftKeyAlwaysCommitUppercaseCharacters", false);
            _chkSimplexShiftUppercase.Checked = true;
            bool simShiftSaved = _genericDocs["Generic-simplex-cin"].GetBool("ShiftKeyAlwaysCommitUppercaseCharacters", false) &&
                                 !_genericDocs["Generic-simplex5-hk-cin"].GetBool("ShiftKeyAlwaysCommitUppercaseCharacters", false);
            SelectPage(_tabGeneric);
            bool genShiftMirrored = SelectGenericModuleForTest("Generic-cj-cin") && _chkGenShiftUppercase.Checked;
            _chkGenShiftUppercase.Checked = false;
            SelectPage(_tabCangjieSimplex);
            bool genShiftClearedBack = !_chkCjShiftUppercase.Checked &&
                                       !_genericDocs["Generic-cj-cin"].GetBool("ShiftKeyAlwaysCommitUppercaseCharacters", false);
            _chkSimplexShiftUppercase.Checked = false;
            ClearDirty();
            if (!cjShiftSaved || !simShiftSaved || !genShiftMirrored || !genShiftClearedBack)
            {
                return false;
            }

            // 5. Verify built-in symbols populate tab 6 (when system lexicon exists) and stay read-only
            if (File.Exists(_systemDbPath))
            {
                SelectPage(_tabSnippets);
                if (_builtInCannedCategories.Count == 0 || _lstSnippetCategories.Items.Count == 0)
                {
                    return false;
                }
                int builtInIdx = -1;
                for (int i = 0; i < _lstSnippetCategories.Items.Count; ++i)
                {
                    var ce = _lstSnippetCategories.Items[i] as CannedCategoryEntry;
                    if (ce != null && ce.IsBuiltIn)
                    {
                        builtInIdx = i;
                        break;
                    }
                }
                if (builtInIdx < 0) return false;
                _lstSnippetCategories.SelectedIndex = builtInIdx;
                if (_lstSnippetItems.Items.Count == 0 || _btnSnippetRemCat.Enabled || _btnSnippetAddItem.Enabled)
                {
                    return false;
                }

                // 6. Verify NewYale/Yale scheme-aware Phrase Editor round-trip ("真係" -> "jan hai" -> stored as "粵:zan,hai")
                //    AND that switching Cantonese scheme refreshes untouched auto-filled readings cleanly.
                SelectPage(_tabPhrases);
                SelectComboByKey(_cmbCantoScheme, "NewYale");
                SelectComboByKey(_cmbPhraseReadingMode, "Cantonese");
                _userEditedReading = false;
                _txtNewPhrase.Text = "\u771F\u4FC2"; // 真係
                string newYaleAuto = (_txtNewReading.Text ?? string.Empty).Trim();
                if (!string.Equals(newYaleAuto, "jan hai", StringComparison.OrdinalIgnoreCase))
                {
                    return false;
                }
                SelectComboByKey(_cmbCantoScheme, "Yale");
                string yaleAuto = (_txtNewReading.Text ?? string.Empty).Trim();
                if (!string.Equals(yaleAuto, "jan hai", StringComparison.OrdinalIgnoreCase))
                {
                    return false;
                }
                SelectComboByKey(_cmbCantoScheme, "Jyutping");
                string jpAuto = (_txtNewReading.Text ?? string.Empty).Trim();
                if (!string.Equals(jpAuto, "zan hai", StringComparison.OrdinalIgnoreCase))
                {
                    return false;
                }
                SelectComboByKey(_cmbCantoScheme, "NewYale");
                if (!string.Equals((_txtNewReading.Text ?? string.Empty).Trim(), "jan hai", StringComparison.OrdinalIgnoreCase))
                {
                    return false;
                }
                AddUserPhrase();
                bool storedCanonicalZanHai = false;
                for (int r = 0; r < _phraseGrid.Rows.Count; ++r)
                {
                    if (string.Equals(Convert.ToString(_phraseGrid.Rows[r].Cells[0].Value), "\u771F\u4FC2", StringComparison.Ordinal))
                    {
                        var key = _phraseGrid.Rows[r].Tag as PhraseRowKey;
                        storedCanonicalZanHai = (key != null && string.Equals(key.Reading, "\u7CB5:zan,hai", StringComparison.Ordinal));
                        _phraseGrid.ClearSelection();
                        _phraseGrid.Rows[r].Selected = true;
                        DeleteSelectedPhrase();
                        break;
                    }
                }
                if (!storedCanonicalZanHai) return false;

                // 6a. Verify Hanyu Pinyin Phrase Editor round-trip ("衞生" -> auto-fills "@PINYIN:" -> stored as "拼:wei,sheng")
                SelectComboByKey(_cmbPhraseReadingMode, "Pinyin");
                _userEditedReading = false;
                _txtNewPhrase.Text = "\u885E\u751F"; // 衞生
                string pyAuto = (_txtNewReading.Text ?? string.Empty).Trim();
                if (string.IsNullOrEmpty(pyAuto) || pyAuto.IndexOf(' ') < 0)
                {
                    return false;
                }
                AddUserPhrase();
                bool storedCanonicalWeiSheng = false;
                for (int r = 0; r < _phraseGrid.Rows.Count; ++r)
                {
                    if (string.Equals(Convert.ToString(_phraseGrid.Rows[r].Cells[0].Value), "\u885E\u751F", StringComparison.Ordinal))
                    {
                        var key = _phraseGrid.Rows[r].Tag as PhraseRowKey;
                        storedCanonicalWeiSheng = (key != null && string.Equals(key.Reading, "\u62FC:wei,sheng", StringComparison.Ordinal));
                        _phraseGrid.ClearSelection();
                        _phraseGrid.Rows[r].Selected = true;
                        DeleteSelectedPhrase();
                        break;
                    }
                }
                SelectComboByKey(_cmbPhraseReadingMode, "Cantonese");
                if (!storedCanonicalWeiSheng) return false;

                // 6b. Wave 2B C-M10: Verify CreateEditPhraseDialog displays Yale ("jan", "hai") for "真係" ("粵:zan,hai"),
                //     saves without corrupting Yale `jan` into Jyutping `jan`, rejects retired abbreviation prefix,
                //     and handles "粵調:" cleanly.
                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, "\u771F\u4FC2", "yale:jan,hai") == 0)
                    return false;
                Func<Control, List<ComboBox>> collectCombos = null;
                collectCombos = (rootCtrl) =>
                {
                    var found = new List<ComboBox>();
                    foreach (Control child in rootCtrl.Controls)
                    {
                        var cb = child as ComboBox;
                        if (cb != null) found.Add(cb);
                        if (child.HasChildren) found.AddRange(collectCombos(child));
                    }
                    return found;
                };
                using (Form editYaleDlg = CreateEditPhraseDialog(new PhraseRowKey("\u771F\u4FC2", "\u7CB5:zan,hai")))
                {
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(editYaleDlg);
                        List<ComboBox> cbs = collectCombos(editYaleDlg);
                        if (cbs.Count != 2 ||
                            !string.Equals(cbs[0].Text, "jan", StringComparison.Ordinal) ||
                            !string.Equals(cbs[1].Text, "hai", StringComparison.Ordinal) ||
                            !cbs[0].Items.Contains("jan"))
                        {
                            return false;
                        }
                        var saveBtn = editYaleDlg.AcceptButton as Button;
                        if (saveBtn == null) return false;
                        saveBtn.PerformClick();
                        if (editYaleDlg.DialogResult != DialogResult.OK) return false;
                    }
                    finally
                    {
                        editYaleDlg.Hide();
                    }
                }
                RefreshPhraseGrid();
                bool editPreservedZanHai = false;
                for (int r = 0; r < _phraseGrid.Rows.Count; ++r)
                {
                    if (string.Equals(Convert.ToString(_phraseGrid.Rows[r].Cells[0].Value), "\u771F\u4FC2", StringComparison.Ordinal))
                    {
                        var key = _phraseGrid.Rows[r].Tag as PhraseRowKey;
                        editPreservedZanHai = (key != null && string.Equals(key.Reading, "\u7CB5:zan,hai", StringComparison.Ordinal));
                        break;
                    }
                }
                PhraseNative.KeyKeyPhrase_DeletePhrase(_userPhraseDbPath, "\u771F\u4FC2", "\u7CB5:zan,hai");
                if (!editPreservedZanHai) return false;

                // Verify retired abbreviation prefix is rejected while "粵調:" (toned) edit round-trips cleanly
                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, "\u5514\u8A72\u6652", "ca:mgs") != 0)
                    return false;

                if (PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, "\u65E5", "\u7CB5\u8ABF:jat6") == 0)
                    return false;
                using (Form editTonedDlg = CreateEditPhraseDialog(new PhraseRowKey("\u65E5", "\u7CB5\u8ABF:jat6")))
                {
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(editTonedDlg);
                        List<ComboBox> cbs = collectCombos(editTonedDlg);
                        var saveBtn = editTonedDlg.AcceptButton as Button;
                        if (cbs.Count != 1 || cbs[0].Text != "jat6" || saveBtn == null) return false;
                        saveBtn.PerformClick();
                        if (editTonedDlg.DialogResult != DialogResult.OK) return false;
                    }
                    finally
                    {
                        editTonedDlg.Hide();
                    }
                }
                RefreshPhraseGrid();
                bool editPreservedToned = false;
                for (int r = 0; r < _phraseGrid.Rows.Count; ++r)
                {
                    if (string.Equals(Convert.ToString(_phraseGrid.Rows[r].Cells[0].Value), "\u65E5", StringComparison.Ordinal))
                    {
                        var key = _phraseGrid.Rows[r].Tag as PhraseRowKey;
                        editPreservedToned = (key != null && string.Equals(key.Reading, "\u7CB5\u8ABF:jat6", StringComparison.Ordinal));
                        break;
                    }
                }
                PhraseNative.KeyKeyPhrase_DeletePhrase(_userPhraseDbPath, "\u65E5", "\u7CB5\u8ABF:jat6");
                if (!editPreservedToned) return false;
                RefreshPhraseGrid();
            }

            // 7. Wave 3 C-m7: Last-module uncheck rejection must NOT mark dirty, and custom
            //    CandidateSelectionKeys must survive PopulateControls() without resetting to preset 0.
            var savedChecks = new bool[_chkModules.Items.Count];
            for (int i = 0; i < _chkModules.Items.Count; ++i)
            {
                savedChecks[i] = _chkModules.GetItemChecked(i);
            }
            for (int i = 1; i < _chkModules.Items.Count; ++i)
            {
                if (_chkModules.GetItemChecked(i)) _chkModules.SetItemChecked(i, false);
            }
            if (!_chkModules.GetItemChecked(0)) _chkModules.SetItemChecked(0, true);
            ClearDirty();
            _chkModules.SetItemChecked(0, false);
            bool lastModuleGuardClean = _chkModules.GetItemChecked(0) && !IsApplyEnabledForTest();
            for (int i = 0; i < savedChecks.Length; ++i)
            {
                if (_chkModules.GetItemChecked(i) != savedChecks[i]) _chkModules.SetItemChecked(i, savedChecks[i]);
            }
            ClearDirty();
            if (!lastModuleGuardClean) return false;

            string origCantoSelKeys = _cantoneseDoc.GetString("CandidateSelectionKeys", "1234567890");
            string origSmartSelKeys = _smartDoc.GetString("CandidateSelectionKeys", "123456789");
            _cantoneseDoc.SetString("CandidateSelectionKeys", "qwertasdf");
            _smartDoc.SetString("CandidateSelectionKeys", "12345");
            _suppressDirty = true;
            try
            {
                PopulateControls();
            }
            finally
            {
                _suppressDirty = false;
            }
            bool customSelKeysPreserved =
                string.Equals(Convert.ToString(_cmbCantoSelKeys.SelectedItem), "qwertasdf", StringComparison.Ordinal) &&
                string.Equals(Convert.ToString(_cmbSelKeys.SelectedItem), "12345", StringComparison.Ordinal);
            _cantoneseDoc.SetString("CandidateSelectionKeys", origCantoSelKeys);
            _smartDoc.SetString("CandidateSelectionKeys", origSmartSelKeys);
            _cmbCantoSelKeys.Items.Remove("qwertasdf");
            _cmbSelKeys.Items.Remove("12345");
            _suppressDirty = true;
            try
            {
                PopulateControls();
            }
            finally
            {
                _suppressDirty = false;
            }
            if (!customSelKeysPreserved) return false;

            // 8. Wave 3 C-m7 & C-m8: Disk-committed .cin import via IPC/drag-drop must preserve clean
            //    dirty state (Apply stays disabled) and unsuppress mixed-case prior ModulesSuppressedFromUI entries.
            string tempCinSrc = Path.Combine(Path.GetTempPath(), "HKTestCase.cin");
            try
            {
                File.WriteAllText(
                    tempCinSrc,
                    "%gen_inp\r\n%ename HKTestCase\r\n%cname 測試表\r\n%selkey 123456789\r\n%keyname begin\r\na 日\r\n%keyname end\r\n%chardef begin\r\na 日\r\n%chardef end\r\n",
                    new UTF8Encoding(false));
                string expectedCinId = CinHelper.ModuleIdFromFileName("HKTestCase.cin");
                string generalPathForCin = PlistStore.PathForModule(_userDir);
                PlistDocument origGeneralDoc = PlistStore.Load(generalPathForCin);
                List<string> origSup = origGeneralDoc.GetArray("ModulesSuppressedFromUI");
                List<string> seededSup = new List<string>(origSup);
                seededSup.Add(expectedCinId.ToUpperInvariant());
                origGeneralDoc.SetArray("ModulesSuppressedFromUI", seededSup);
                PlistStore.SaveAtomic(generalPathForCin, origGeneralDoc);
                _generalDoc = PlistStore.Load(generalPathForCin);

                ClearDirty();
                HandleIpcCommand("IMPORT_CIN:" + tempCinSrc);
                bool ipcCleanApply = !IsApplyEnabledForTest();
                bool cinInstalledAndChecked = false;
                for (int i = 0; i < _chkModules.Items.Count; ++i)
                {
                    var modItem = _chkModules.Items[i] as ModuleListItem;
                    if (modItem != null && string.Equals(modItem.Id, expectedCinId, StringComparison.OrdinalIgnoreCase))
                    {
                        cinInstalledAndChecked = _chkModules.GetItemChecked(i);
                        break;
                    }
                }
                List<string> afterImportSup = PlistStore.Load(generalPathForCin).GetArray("ModulesSuppressedFromUI");
                bool unsuppressedCaseInsensitive = !afterImportSup.Exists(
                    x => string.Equals(x, expectedCinId, StringComparison.OrdinalIgnoreCase));

                // Clean removal must keep Apply disabled; pre-existing dirty state must remain enabled.
                ClearDirty();
                CinHelper.RemoveInstalledCin(_userDir, expectedCinId);
                _genericDocs.Remove(expectedCinId);
                ApplyCinInventoryRefreshPreservingDirty(null, null, false, false);
                bool removeCleanApply = !IsApplyEnabledForTest();

                origGeneralDoc.SetArray("ModulesSuppressedFromUI", origSup);
                PlistStore.SaveAtomic(generalPathForCin, origGeneralDoc);
                _generalDoc = PlistStore.Load(generalPathForCin);
                RefreshAfterCinInventoryChanged(null);
                SelectPage(_tabGeneral);

                if (!ipcCleanApply || !cinInstalledAndChecked || !unsuppressedCaseInsensitive || !removeCleanApply)
                {
                    return false;
                }
            }
            finally
            {
                try { if (File.Exists(tempCinSrc)) File.Delete(tempCinSrc); } catch { }
            }

            // 9. Post-v1.0.13 CodeRabbit hardening: custom non-preset UseOverrideTable values in .plist
            //    must survive PopulateControls / Generic pane option edits without mutating ComboBox.Items,
            //    and selecting any preset (including index 0 Full-Width) must clear the custom Tag cleanly.
            string origCantoPunct = _cantoneseDoc.GetString("UseOverrideTable", string.Empty);
            PlistDocument nyDocForPunct = _genericDocs["Generic-NewYale-cin"];
            string origNyPunct = nyDocForPunct.GetString("UseOverrideTable", string.Empty);
            bool origNyDynFreq = nyDocForPunct.GetBool("UseDynamicFrequency", true);
            _cantoneseDoc.SetString("UseOverrideTable", "Punctuations-custom-canto-cin");
            nyDocForPunct.SetString("UseOverrideTable", "Punctuations-custom-gen-cin");
            _suppressDirty = true;
            try
            {
                PopulateControls();
            }
            finally
            {
                _suppressDirty = false;
            }
            bool customCantoPreserved =
                _cmbCantoPunctStyle.Items.Count == 3 &&
                _cmbCantoPunctStyle.SelectedIndex == -1 &&
                string.Equals(EffectivePunctuationStyleKey(_cmbCantoPunctStyle), "Punctuations-custom-canto-cin", StringComparison.Ordinal);
            SelectPage(_tabGeneric);
            bool customGenSelected = SelectGenericModuleForTest("Generic-NewYale-cin");
            bool customGenLoaded =
                customGenSelected &&
                _cmbGenPunctStyle.Items.Count == 3 &&
                _cmbGenPunctStyle.SelectedIndex == -1 &&
                string.Equals(EffectivePunctuationStyleKey(_cmbGenPunctStyle), "Punctuations-custom-gen-cin", StringComparison.Ordinal);
            _chkGenDynamicFreq.Checked = !origNyDynFreq;
            bool customGenSurvivedOtherEdit =
                string.Equals(nyDocForPunct.GetString("UseOverrideTable", string.Empty), "Punctuations-custom-gen-cin", StringComparison.Ordinal);
            _cmbGenPunctStyle.SelectedIndex = 0; // Explicitly pick Full-Width preset (index 0)
            bool customGenClearedToPreset0 =
                _cmbGenPunctStyle.Tag == null &&
                string.Equals(nyDocForPunct.GetString("UseOverrideTable", "x"), string.Empty, StringComparison.Ordinal);
            _cmbCantoPunctStyle.SelectedIndex = 2; // Explicitly pick Half-Width preset (index 2)
            bool customCantoClearedToPreset2 =
                _cmbCantoPunctStyle.Tag == null &&
                string.Equals(EffectivePunctuationStyleKey(_cmbCantoPunctStyle), "Punctuations-cj-halfwidth-cin", StringComparison.Ordinal);

            _cantoneseDoc.SetString("UseOverrideTable", origCantoPunct);
            nyDocForPunct.SetString("UseOverrideTable", origNyPunct);
            nyDocForPunct.SetBool("UseDynamicFrequency", origNyDynFreq);
            _suppressDirty = true;
            try
            {
                PopulateControls();
            }
            finally
            {
                _suppressDirty = false;
            }
            SelectPage(_tabGeneral);
            if (!customCantoPreserved || !customGenLoaded || !customGenSurvivedOtherEdit ||
                !customGenClearedToPreset0 || !customCantoClearedToPreset2)
            {
                return false;
            }

            ClearDirty();
            return true;
        }

        public bool IsAboutTabSelectedForTest()
        {
            return _activePage == _tabAbout;
        }

        public void TriggerIpcForTest(string cmd)
        {
            if (!IsHandleCreated)
            {
                IntPtr unused = Handle;
            }
            HandleIpcCommand(cmd);
        }

        public void SetSimulatedUpdateAvailableForTest(string version, string releaseUrl)
        {
            ApplyUpdateAvailableUi(new UpdateCheckResult
            {
                Status = UpdateCheckStatus.UpdateAvailable,
                CurrentVersion = UpdateChecker.GetCurrentVersion(),
                LatestVersion = version,
                ReleasePageUrl = releaseUrl,
                SetupAssetName = "KeyKeyWin-Setup-" + version + ".exe",
                SetupDownloadUrl = "https://github.com/keithligh/KeyKeyWin/releases/download/v" + version + "/KeyKeyWin-Setup-" + version + ".exe",
                SetupAssetSize = 14 * 1024 * 1024,
                Sha256SumsDownloadUrl = "https://github.com/keithligh/KeyKeyWin/releases/download/v" + version + "/SHA256SUMS.txt"
            });
        }

        public void ResetUpdateUiForTest()
        {
            AbortAndDetachUpdateOperation();
            ApplyUpdateIdleUi();
        }

        public bool TestCancelDownloadPreservesPendingReleaseForTest()
        {
            var tcs = new TaskCompletionSource<VerifiedInstallerResult>();
            bool tokenRegisteredAfterCancelCheck = false;
            try
            {
                WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);
                SelectPage(_tabAbout);
                SetSimulatedUpdateAvailableForTest("1.0.7", "https://github.com/keithligh/KeyKeyWin/releases/tag/v1.0.7");

                _updateDownloadOverrideForTest = (info, prog, ct) =>
                {
                    CancellationTokenRegistration reg = ct.Register(() =>
                    {
                        // Verify registering a second callback on ct during cancellation does not throw ObjectDisposedException
                        using (ct.Register(() => { }))
                        {
                            tokenRegisteredAfterCancelCheck = true;
                        }
                        tcs.TrySetCanceled();
                    });
                    tcs.Task.ContinueWith(_ => reg.Dispose());
                    return tcs.Task;
                };

                Task downloadTask = BeginDownloadAndUpgradeCoreAsync();
                Application.DoEvents();
                if (!_updateBusy || _btnCheckUpdate == null || !_btnCheckUpdate.Enabled)
                {
                    return false;
                }

                // Trigger Cancel Download via the real button click handler
                _btnCheckUpdate.PerformClick();
                var sw = Stopwatch.StartNew();
                while (!downloadTask.IsCompleted && sw.ElapsedMilliseconds < 3000)
                {
                    Application.DoEvents();
                    System.Threading.Thread.Sleep(5);
                }

                return downloadTask.IsCompleted &&
                       !downloadTask.IsFaulted &&
                       tokenRegisteredAfterCancelCheck &&
                       !_updateBusy &&
                       _pendingUpdate != null &&
                       string.Equals(_pendingUpdate.LatestVersion, "1.0.7", StringComparison.Ordinal) &&
                       _btnInstallUpdate != null && _btnInstallUpdate.Visible && _btnInstallUpdate.Enabled &&
                       _btnCheckUpdate != null && _btnCheckUpdate.Enabled &&
                       _prgUpdate != null && !_prgUpdate.Visible;
            }
            finally
            {
                _updateDownloadOverrideForTest = null;
                tcs.TrySetCanceled();
                ResetUpdateUiForTest();
                Hide();
            }
        }

        public bool TestLaunchFailureShowsDistinctMessageForTest()
        {
            try
            {
                WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);
                SelectPage(_tabAbout);
                SetSimulatedUpdateAvailableForTest("1.0.7", "https://github.com/keithligh/KeyKeyWin/releases/tag/v1.0.7");
                string missingExe = Path.Combine(Path.GetTempPath(), "keykey-missing-" + Guid.NewGuid().ToString("N") + ".exe");

                _updateDownloadOverrideForTest = (info, prog, ct) => Task.FromResult(new VerifiedInstallerResult
                {
                    InstallerPath = missingExe,
                    StageDirectory = Path.GetTempPath(),
                    VerifiedSha256Hex = new string('a', 64),
                    FileBytes = 4096
                });

                Task downloadTask = BeginDownloadAndUpgradeCoreAsync();
                var sw = Stopwatch.StartNew();
                while (!downloadTask.IsCompleted && sw.ElapsedMilliseconds < 3000)
                {
                    Application.DoEvents();
                    System.Threading.Thread.Sleep(5);
                }

                string status = _lblUpdateStatus != null ? (_lblUpdateStatus.Text ?? "") : "";
                bool hasLaunchMsg = status.IndexOf("無法自動啟動", StringComparison.Ordinal) >= 0 ||
                                    status.IndexOf("无法自动启动", StringComparison.Ordinal) >= 0 ||
                                    status.IndexOf("could not be launched", StringComparison.OrdinalIgnoreCase) >= 0;
                bool hasFalseDownloadErr = status.IndexOf("下載或 SHA-256 驗證失敗", StringComparison.Ordinal) >= 0 ||
                                           status.IndexOf("下载或 SHA-256 验证失败", StringComparison.Ordinal) >= 0 ||
                                           status.IndexOf("Download or SHA-256 verification failed", StringComparison.OrdinalIgnoreCase) >= 0;

                return downloadTask.IsCompleted &&
                       !downloadTask.IsFaulted &&
                       !_updateBusy &&
                       hasLaunchMsg &&
                       !hasFalseDownloadErr &&
                       _btnInstallUpdate != null && _btnInstallUpdate.Enabled &&
                       _btnCheckUpdate != null && _btnCheckUpdate.Enabled;
            }
            finally
            {
                _updateDownloadOverrideForTest = null;
                ResetUpdateUiForTest();
                Hide();
            }
        }

        public void SetShiftCommitRawAsciiForTest(bool enabled)
        {
            if (_chkShiftCommitRawAscii != null)
            {
                _chkShiftCommitRawAscii.Checked = enabled;
            }
        }

        public void SetShiftToggleForTest(bool enabled)
        {
            if (_chkShiftToggle != null)
            {
                _chkShiftToggle.Checked = enabled;
            }
        }

        public void SetCapsLockAlphaForTest(bool enabled)
        {
            if (_chkCapsLockAlpha != null)
            {
                _chkCapsLockAlpha.Checked = enabled;
            }
        }

        public bool IsShiftToggleCheckedForTest()
        {
            return _chkShiftToggle != null && _chkShiftToggle.Checked;
        }

        public bool IsShiftCommitRawAsciiCheckedForTest()
        {
            return _chkShiftCommitRawAscii != null && _chkShiftCommitRawAscii.Checked;
        }

        public bool IsCapsLockAlphaCheckedForTest()
        {
            return _chkCapsLockAlpha != null && _chkCapsLockAlpha.Checked;
        }

        public bool IsInitialModeComboEnabledForTest()
        {
            return _cmbInitialMode != null && _cmbInitialMode.Enabled;
        }

        public bool IsInitialModeCapsHintVisibleForTest()
        {
            if (_lblInitialModeCapsHint == null) return false;
            return Visible ? _lblInitialModeCapsHint.Visible : _initialModeCapsHintVisible;
        }

        public void SetInitialModeForTest(string modeKey)
        {
            if (_cmbInitialMode != null)
            {
                SelectComboByKey(_cmbInitialMode, modeKey);
            }
        }

        public string GetInitialModeForTest()
        {
            return _cmbInitialMode != null ? SelectedComboKey(_cmbInitialMode, "Chinese") : "Chinese";
        }

        public void SetShiftSpaceFullWidthForTest(bool enabled)
        {
            if (_chkShiftSpaceFullWidth != null)
            {
                _chkShiftSpaceFullWidth.Checked = enabled;
            }
        }

        public bool IsShiftSpaceFullWidthCheckedForTest()
        {
            return _chkShiftSpaceFullWidth != null && _chkShiftSpaceFullWidth.Checked;
        }

        public void SetAssociatedPhraseSpacePagesForTest(bool enabled)
        {
            if (_chkAssociatedPhraseSpacePages != null)
            {
                _chkAssociatedPhraseSpacePages.Checked = enabled;
            }
        }

        public bool IsAssociatedPhraseSpacePagesCheckedForTest()
        {
            return _chkAssociatedPhraseSpacePages != null && _chkAssociatedPhraseSpacePages.Checked;
        }

        public bool IsAssociatedPhraseSpacePagesEnabledForTest()
        {
            return _chkAssociatedPhraseSpacePages != null && _chkAssociatedPhraseSpacePages.Enabled;
        }

        public void SetCantoShowPronunciationForTest(bool enabled)
        {
            if (_chkCantoShowPronunciation != null)
            {
                _chkCantoShowPronunciation.Checked = enabled;
            }
        }

        public bool IsCantoShowPronunciationCheckedForTest()
        {
            return _chkCantoShowPronunciation != null && _chkCantoShowPronunciation.Checked;
        }

        public bool TestAuthorCreditLinksForTest()
        {
            if (_cmbUiLang == null || _cmbUiLang.Items.Count < 1 ||
                !(_cmbUiLang.Items[0] is KeyValuePair<string, string>) ||
                !string.Equals(((KeyValuePair<string, string>)_cmbUiLang.Items[0]).Key, "zh-HK", StringComparison.Ordinal) ||
                !string.Equals(((KeyValuePair<string, string>)_cmbUiLang.Items[0]).Value, "繁體中文", StringComparison.Ordinal))
            {
                return false;
            }
            return _lnkAuthorCredit != null &&
                   _lnkAuthorCredit.Text.IndexOf("Keith Li", StringComparison.Ordinal) >= 0 &&
                   _lnkAuthorCredit.Text.IndexOf("linkedin.com", StringComparison.OrdinalIgnoreCase) < 0 &&
                   _lnkAuthorCredit.Links.Count == 2 &&
                   string.Equals(_lnkAuthorCredit.Text.Substring(_lnkAuthorCredit.Links[0].Start, _lnkAuthorCredit.Links[0].Length), "LinkedIn", StringComparison.Ordinal) &&
                   string.Equals(_lnkAuthorCredit.Links[0].LinkData as string, "https://www.linkedin.com/in/keithlihk/", StringComparison.Ordinal) &&
                   string.Equals(_lnkAuthorCredit.Text.Substring(_lnkAuthorCredit.Links[1].Start, _lnkAuthorCredit.Links[1].Length), "keithli.com", StringComparison.Ordinal) &&
                   string.Equals(_lnkAuthorCredit.Links[1].LinkData as string, "https://keithli.com/", StringComparison.Ordinal);
        }

        public void VerifyAllTabsAndDialogsLayoutForTest()
        {
            Action<string> verifyAllViews = (variantTag) =>
            {
                string scaleStr = _dpiScale.ToString("0.00", CultureInfo.InvariantCulture);
                using (Font tabFont = WinFormsDpiHelper.CreateFont("Microsoft JhengHei UI", 8.5f, _dpiScale, FontStyle.Bold))
                {
                    for (int i = 0; i < _toolbarButtons.Count; ++i)
                    {
                        ToolbarTabButton tb = _toolbarButtons[i];
                        Size lblSz = TextRenderer.MeasureText(tb.Text, tabFont, new Size(int.MaxValue, int.MaxValue), TextFormatFlags.NoPrefix | TextFormatFlags.SingleLine);
                        if (tb.ClientSize.Width + 2 < lblSz.Width + S(6))
                        {
                            throw new Exception("Toolbar tab '" + tb.Text + "' truncated at Preferences[" + _lang + "," + variantTag + ",scale=" + scaleStr + "]: width=" + tb.ClientSize.Width + ", labelW=" + lblSz.Width);
                        }
                        if (tb.ClientSize.Height < S(16) + lblSz.Height + S(8))
                        {
                            throw new Exception("Toolbar tab '" + tb.Text + "' too short at Preferences[" + _lang + "," + variantTag + ",scale=" + scaleStr + "]: height=" + tb.ClientSize.Height);
                        }
                    }
                }

                for (int p = 0; p < _pages.Count; ++p)
                {
                    SelectPageByIndexForTest(p);
                    PerformLayout();
                    Application.DoEvents();
                    WinFormsDpiHelper.VerifyNoClippedControls(
                        this,
                        "PreferencesForm[" + _lang + "," + variantTag + ",tab=" + p + ",scale=" + scaleStr + "]",
                        _dpiScale);
                    if (p == 5 && _phraseGrid != null && _phraseGrid.RowTemplate != null)
                    {
                        int expectedRowH = Math.Max(24, S(28));
                        if (_phraseGrid.RowTemplate.Height != expectedRowH)
                        {
                            throw new Exception("Phrase grid RowTemplate.Height mismatch at Preferences[" + _lang + "," + variantTag + ",scale=" + scaleStr + "]: got " + _phraseGrid.RowTemplate.Height + ", expected " + expectedRowH);
                        }
                        for (int r = 0; r < _phraseGrid.Rows.Count; ++r)
                        {
                            if (!_phraseGrid.Rows[r].IsNewRow && _phraseGrid.Rows[r].Height != expectedRowH)
                            {
                                throw new Exception("Phrase grid row[" + r + "].Height mismatch at Preferences[" + _lang + "," + variantTag + ",scale=" + scaleStr + "]: got " + _phraseGrid.Rows[r].Height + ", expected " + expectedRowH);
                            }
                        }
                    }
                }

                // Also verify Tab 0 (General) with Caps Lock toggle active so _lblInitialModeCapsHint
                // wrapping label is checked across all DPI/locale/compact1024 sweeps.
                bool origCapsForLayout = _chkCapsLockAlpha != null && _chkCapsLockAlpha.Checked;
                bool origShiftForLayout = _chkShiftToggle != null && _chkShiftToggle.Checked;
                bool origCommitAsciiForLayout = _chkShiftCommitRawAscii != null && _chkShiftCommitRawAscii.Checked;
                try
                {
                    SelectPage(_tabGeneral);
                    if (_chkCapsLockAlpha != null)
                    {
                        _chkCapsLockAlpha.Checked = true;
                    }
                    PerformLayout();
                    Application.DoEvents();
                    if (IsInitialModeComboEnabledForTest() || !IsInitialModeCapsHintVisibleForTest())
                    {
                        throw new Exception("InitialInputMode lock/hint state mismatch at PreferencesForm[" + _lang + "," + variantTag + ",tab=0-capsLockHint,scale=" + scaleStr + "]");
                    }
                    WinFormsDpiHelper.VerifyNoClippedControls(
                        this,
                        "PreferencesForm[" + _lang + "," + variantTag + ",tab=0-capsLockHint,scale=" + scaleStr + "]",
                        _dpiScale);
                }
                finally
                {
                    bool prevSup = _suppressDirty;
                    _suppressDirty = true;
                    try
                    {
                        if (_chkCapsLockAlpha != null) _chkCapsLockAlpha.Checked = origCapsForLayout;
                        if (_chkShiftToggle != null) _chkShiftToggle.Checked = origShiftForLayout;
                        if (_chkShiftCommitRawAscii != null) _chkShiftCommitRawAscii.Checked = origCommitAsciiForLayout;
                        RefreshInitialModeControlState();
                    }
                    finally
                    {
                        _suppressDirty = prevSup;
                    }
                }

                // Also verify Tab 3 (Generic) with Generic-stroke5-cin selected so contextual G6 Numpad
                // GroupBox + wrapping hint label are checked across all DPI/locale/compact1024 sweeps,
                // and verify it hides cleanly when switching to a non-stroke5 module while Form is shown.
                SelectPage(_tabGeneric);
                if (SelectGenericModuleForTest("Generic-NewYale-cin"))
                {
                    PerformLayout();
                    Application.DoEvents();
                    if (IsStroke5NumpadGroupVisibleForTest())
                    {
                        throw new Exception("Stroke5 G6 Numpad GroupBox unexpectedly visible on NewYale at PreferencesForm[" + _lang + "," + variantTag + ",scale=" + scaleStr + "]");
                    }
                }
                if (SelectGenericModuleForTest("Generic-stroke5-cin"))
                {
                    PerformLayout();
                    Application.DoEvents();
                    if (!IsStroke5NumpadGroupVisibleForTest())
                    {
                        throw new Exception("Stroke5 G6 Numpad GroupBox was not visible at PreferencesForm[" + _lang + "," + variantTag + ",tab=3-stroke5Numpad,scale=" + scaleStr + "]");
                    }
                    WinFormsDpiHelper.VerifyNoClippedControls(
                        this,
                        "PreferencesForm[" + _lang + "," + variantTag + ",tab=3-stroke5Numpad,scale=" + scaleStr + "]",
                        _dpiScale);
                }

                // Also verify Tab 8 (About) zero-clip layout when Update Available buttons + longer status text are active
                SelectPage(_tabAbout);
                SetSimulatedUpdateAvailableForTest("1.0.7", "https://github.com/keithligh/KeyKeyWin/releases/tag/v1.0.7");
                PerformLayout();
                Application.DoEvents();
                WinFormsDpiHelper.VerifyNoClippedControls(
                    this,
                    "PreferencesForm[" + _lang + "," + variantTag + ",tab=8-updateAvailable,scale=" + scaleStr + "]",
                    _dpiScale);
                ResetUpdateUiForTest();
            };

            bool seededLayoutPhrase = false;
            const string layoutProbePhrase = "\u5514\u8A72\u6652";
            const string layoutProbeReading = "\u7CB5:m,goi,saai";
            try
            {
                if (PhraseNative.KeyKeyPhrase_GetCount(_userPhraseDbPath) == 0 &&
                    PhraseNative.KeyKeyPhrase_AddOrUpdate(_userPhraseDbPath, layoutProbePhrase, layoutProbeReading) != 0)
                {
                    seededLayoutPhrase = true;
                    if (_phraseGridLoaded)
                    {
                        RefreshPhraseGrid();
                    }
                }
                WinFormsDpiHelper.PrepareOffScreenForLayoutTest(this);
                string curVer = UpdateChecker.GetCurrentVersion();
                if (string.IsNullOrEmpty(Text) || Text.IndexOf(curVer, StringComparison.Ordinal) < 0)
                {
                    throw new Exception("PreferencesForm title missing current version '" + curVer + "' at lang=" + _lang + ": got '" + Text + "'");
                }
                Size defaultSize = Size;
                if (_testDpiScale.HasValue)
                {
                    Size expectedDefault = SSize(880, 690);
                    Size expectedMin = SSize(840, 620);
                    if (Size != expectedDefault || MinimumSize != expectedMin)
                    {
                        throw new Exception("Simulated DPI canvas clamped at scale=" + _dpiScale.ToString("0.00", CultureInfo.InvariantCulture) + ": size=" + Size + " (expected " + expectedDefault + "), min=" + MinimumSize + " (expected " + expectedMin + ")");
                    }
                }
                verifyAllViews("default");

                // Exercise MinimumSize (840x620 DIPs) to guarantee zero clipping when user shrinks window
                Size = MinimumSize;
                PerformLayout();
                Application.DoEvents();
                verifyAllViews("minSize");
                Size = defaultSize;
                PerformLayout();
                Application.DoEvents();

                // Exercise live Per-Monitor DPI rescale round-trip (1.0x -> 1.5x -> 1.0x)
                if (_testDpiScale.HasValue && Math.Abs(_testDpiScale.Value - 1.0f) < 0.01f)
                {
                    WinFormsDpiHelper.RescaleFormForTest(this, 1.0f, 1.5f, ref _dpiScale, _fonts, 840, 620, () =>
                    {
                        RefreshDpiBitmaps();
                        FitAllComboBoxes();
                        FitModuleListExactRows();
                        if (_previewPanel != null) _previewPanel.Invalidate();
                    });
                    Application.DoEvents();
                    verifyAllViews("dpiRescale150");
                    if (_phraseGrid != null)
                    {
                        SelectPageByIndexForTest(5);
                        PerformLayout();
                        Application.DoEvents();
                        if (_phraseGrid.ColumnHeadersDefaultCellStyle.Font == null ||
                            _phraseGrid.ColumnHeadersDefaultCellStyle.Font.Height <= 0)
                        {
                            throw new Exception("Phrase grid header font invalid after 1.0x->1.5x DPI rescale.");
                        }
                        using (var gridBmp = new Bitmap(Math.Max(1, _phraseGrid.Width), Math.Max(1, _phraseGrid.Height)))
                        {
                            _phraseGrid.DrawToBitmap(gridBmp, new Rectangle(0, 0, gridBmp.Width, gridBmp.Height));
                            int usedH = _phraseGrid.ColumnHeadersHeight + (_phraseGrid.Rows.Count * Math.Max(24, S(28)));
                            if (gridBmp.Width > 16 && gridBmp.Height > usedH + 24)
                            {
                                Color bottomPx = gridBmp.GetPixel(gridBmp.Width / 2, gridBmp.Height - 6);
                                if (bottomPx.R < 250 || bottomPx.G < 250 || bottomPx.B < 250)
                                {
                                    throw new Exception("Phrase grid bottom viewport unpainted after DPI rescale (RGB=" + bottomPx.R + "," + bottomPx.G + "," + bottomPx.B + ").");
                                }
                            }
                        }
                    }

                    // Simulate 1024x768 monitor WM_GETMINMAXINFO clamping (SM_CXMAXTRACK = 1036px) at 1.5x DPI
                    // so multi-line GroupBox wrapping regressions are caught locally as well as on headless CI runners.
                    Size rescaledSize = Size;
                    MinimumSize = Size.Empty;
                    Size = new Size(Math.Min(rescaledSize.Width, 1036), Math.Min(rescaledSize.Height, 768));
                    PerformLayout();
                    Application.DoEvents();
                    verifyAllViews("dpiRescale150_compact1024");
                    Size = rescaledSize;
                    MinimumSize = WinFormsDpiHelper.ScaleSize(840, 620, _dpiScale);
                    PerformLayout();
                    Application.DoEvents();

                    WinFormsDpiHelper.RescaleFormForTest(this, 1.5f, 1.0f, ref _dpiScale, _fonts, 840, 620, () =>
                    {
                        RefreshDpiBitmaps();
                        FitAllComboBoxes();
                        FitModuleListExactRows();
                        if (_previewPanel != null) _previewPanel.Invalidate();
                    });
                    Application.DoEvents();
                    verifyAllViews("dpiRoundTrip100");
                    if (_phraseGrid != null)
                    {
                        SelectPageByIndexForTest(5);
                        PerformLayout();
                        Application.DoEvents();
                        using (var gridBmp = new Bitmap(Math.Max(1, _phraseGrid.Width), Math.Max(1, _phraseGrid.Height)))
                        {
                            _phraseGrid.DrawToBitmap(gridBmp, new Rectangle(0, 0, gridBmp.Width, gridBmp.Height));
                            int usedH = _phraseGrid.ColumnHeadersHeight + (_phraseGrid.Rows.Count * Math.Max(24, S(28)));
                            if (gridBmp.Width > 16 && gridBmp.Height > usedH + 24)
                            {
                                Color bottomPx = gridBmp.GetPixel(gridBmp.Width / 2, gridBmp.Height - 6);
                                if (bottomPx.R < 250 || bottomPx.G < 250 || bottomPx.B < 250)
                                {
                                    throw new Exception("Phrase grid bottom viewport unpainted after DPI rescale (RGB=" + bottomPx.R + "," + bottomPx.G + "," + bottomPx.B + ").");
                                }
                            }
                        }
                    }
                }

                WinFormsDpiHelper.DpiFontBag exclFonts;
                using (Form exclDlg = CreateExcludedPhrasesDialog(out exclFonts))
                {
                    string scaleStr = _dpiScale.ToString("0.00", CultureInfo.InvariantCulture);
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(exclDlg);
                        WinFormsDpiHelper.VerifyNoClippedControls(
                            exclDlg,
                            "ExcludedPhrasesDialog[" + _lang + ",default,scale=" + scaleStr + "]",
                            _dpiScale);

                        exclDlg.Size = exclDlg.MinimumSize;
                        exclDlg.PerformLayout();
                        Application.DoEvents();
                        WinFormsDpiHelper.VerifyNoClippedControls(
                            exclDlg,
                            "ExcludedPhrasesDialog[" + _lang + ",minSize,scale=" + scaleStr + "]",
                            _dpiScale);

                        if (_testDpiScale.HasValue && Math.Abs(_testDpiScale.Value - 1.0f) < 0.01f)
                        {
                            float exclScale = 1.0f;
                            WinFormsDpiHelper.RescaleFormForTest(exclDlg, 1.0f, 1.5f, ref exclScale, exclFonts, 460, 320, null);
                            Application.DoEvents();
                            using (var dlgBmp = new Bitmap(Math.Max(1, exclDlg.Width), Math.Max(1, exclDlg.Height)))
                            {
                                exclDlg.DrawToBitmap(dlgBmp, new Rectangle(0, 0, dlgBmp.Width, dlgBmp.Height));
                            }
                            WinFormsDpiHelper.VerifyNoClippedControls(
                                exclDlg,
                                "ExcludedPhrasesDialog[" + _lang + ",dpiRescale150,scale=1.50]",
                                exclScale);

                            WinFormsDpiHelper.RescaleFormForTest(exclDlg, 1.5f, 1.0f, ref exclScale, exclFonts, 460, 320, null);
                            Application.DoEvents();
                            using (var dlgBmp = new Bitmap(Math.Max(1, exclDlg.Width), Math.Max(1, exclDlg.Height)))
                            {
                                exclDlg.DrawToBitmap(dlgBmp, new Rectangle(0, 0, dlgBmp.Width, dlgBmp.Height));
                            }
                        }
                    }
                    finally
                    {
                        exclDlg.Hide();
                    }
                }

                using (Form editDlg = CreateEditPhraseDialog(new PhraseRowKey("\u771F\u4FC2", "\u7CB5:zan,hai")))
                {
                    string scaleStr = _dpiScale.ToString("0.00", CultureInfo.InvariantCulture);
                    try
                    {
                        WinFormsDpiHelper.PrepareOffScreenForLayoutTest(editDlg);
                        WinFormsDpiHelper.VerifyNoClippedControls(
                            editDlg,
                            "EditPhraseDialog[" + _lang + ",default,scale=" + scaleStr + "]",
                            _dpiScale);

                        editDlg.Size = editDlg.MinimumSize;
                        editDlg.PerformLayout();
                        Application.DoEvents();
                        WinFormsDpiHelper.VerifyNoClippedControls(
                            editDlg,
                            "EditPhraseDialog[" + _lang + ",minSize,scale=" + scaleStr + "]",
                            _dpiScale);
                    }
                    finally
                    {
                        editDlg.Hide();
                    }
                }
            }
            finally
            {
                if (seededLayoutPhrase)
                {
                    PhraseNative.KeyKeyPhrase_DeletePhrase(_userPhraseDbPath, layoutProbePhrase, layoutProbeReading);
                    if (_phraseGridLoaded)
                    {
                        RefreshPhraseGrid();
                    }
                }
                Hide();
            }
        }
    }
}
